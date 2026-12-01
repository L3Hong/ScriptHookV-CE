#include "DevelopmentGraphics.h"
#include "../Runtime/ScriptScheduler.h"
#include "../Runtime/NativeRuntime.h"
#pragma comment(lib, "user32.lib")
namespace scripthookv_ce::graphics {
DevelopmentGraphics::DevelopmentGraphics(Admission script, PresentPolicy presentation)
    : m_presentation(std::make_shared<Presentation>(presentation)),
      m_session(std::make_shared<GraphicsSession>(script, PresentPolicy{presentation.fingerprint, presentation.version,
                                                                        AdmitPresent, Epoch, m_presentation.get()})) {
    m_session->policyLifetime = m_presentation;
    m_acquisition.store(std::make_shared<VerifiedOwnedAcquisition>(m_session));
}
bool DevelopmentGraphics::AdmitPresent(void *raw, IDXGISwapChain *chain, DWORD owner) noexcept {
    auto &self = *static_cast<Presentation *>(raw);
    DWORD pid{};
    return self.state.load() == Lifecycle::Active && IsWindow(self.window.load()) &&
           GetWindowThreadProcessId(self.window.load(), &pid) == self.windowThread && pid == GetCurrentProcessId() &&
           self.provider.admit && self.provider.admit(self.provider.context, chain, owner);
}
std::uint64_t DevelopmentGraphics::Epoch(void *raw) noexcept {
    auto &self = *static_cast<Presentation *>(raw);
    return self.provider.epoch ? self.provider.epoch(self.provider.context) : 0;
}
bool DevelopmentGraphics::ConfigureOwned(IDXGISwapChain *chain, HWND window, HookProof proof) {
    std::lock_guard lock(m_control);
    if (State() != Lifecycle::Uninitialized || Runtime::InsidePresent())
        return false;
    auto expected = Lifecycle::Uninitialized;
    if (!m_presentation->state.compare_exchange_strong(expected, Lifecycle::Initializing))
        return false;
    DWORD pid{};
    DXGI_SWAP_CHAIN_DESC desc{};
    // The COM reference must already be owned before these calls. HWND/PID
    // validation is corroboration, never permission to follow a GTA global.
    if (!chain || !window || !IsWindow(window) || !GetWindowThreadProcessId(window, &pid) ||
        pid != GetCurrentProcessId() || FAILED(chain->GetDesc(&desc)) || desc.OutputWindow != window ||
        !static_cast<VerifiedOwnedAcquisition *>(m_acquisition.load().get())->Install(chain, proof)) {
        Backend().RequestStop();
        m_presentation->state = Lifecycle::Stopped;
        return false;
    }
    m_presentation->window = window;
    m_presentation->windowThread = GetWindowThreadProcessId(window, nullptr);
    expected = Lifecycle::Initializing;
    if (!m_presentation->state.compare_exchange_strong(expected, Lifecycle::Active)) {
        m_acquisition.load()->RequestStop();
        return false;
    }
    return true;
}
bool DevelopmentGraphics::ConfigureApplicationOwned(const ApplicationGraphicsObjects &objects,
                                                    ApplicationPresentationSource source) {
    std::lock_guard lock(m_control);
    if (State() != Lifecycle::Uninitialized || Runtime::InsidePresent())
        return false;
    auto expected = Lifecycle::Uninitialized;
    if (!m_presentation->state.compare_exchange_strong(expected, Lifecycle::Initializing))
        return false;
    std::shared_ptr<CooperativeOwnedAcquisition> acquisition;
    try {
        acquisition = std::make_shared<CooperativeOwnedAcquisition>();
        if (!acquisition->Bind(objects, std::move(source), m_session)) {
            Backend().RequestStop();
            m_presentation->state = Lifecycle::Stopped;
            return false;
        }
    } catch (...) {
        Backend().RequestStop();
        m_presentation->state = Lifecycle::Stopped;
        return false;
    }
    m_presentation->window = objects.window;
    m_presentation->windowThread = GetWindowThreadProcessId(objects.window, nullptr);
    m_acquisition.store(acquisition);
    expected = Lifecycle::Initializing;
    if (!m_presentation->state.compare_exchange_strong(expected, Lifecycle::Active)) {
        acquisition->RequestStop();
        return false;
    }
    return true;
}
bool DevelopmentGraphics::ConfigurePresentation(PresentPolicy provider) {
    std::lock_guard lock(m_control);
    if (State() != Lifecycle::Uninitialized || !provider.admit || !provider.epoch)
        return false;
    if (!m_session->adapter.ConfigurePolicy(
            {provider.fingerprint, provider.version, AdmitPresent, Epoch, m_presentation.get()}))
        return false;
    m_presentation->provider = provider;
    return true;
}
bool DevelopmentGraphics::RetireOwnedGeneration() {
    if (Runtime::InsidePresent())
        return false;
    std::unique_lock lock(m_control, std::try_to_lock);
    if (!lock.owns_lock())
        return false;
    const auto acquisition = m_acquisition.load();
    if (acquisition->Kind() != AcquisitionKind::VerifiedOwnedHook)
        return false;
    auto state = State();
    if (state == Lifecycle::Active) {
        if (!m_presentation->state.compare_exchange_strong(state, Lifecycle::Initializing))
            return false;
    } else if (state != Lifecycle::Initializing)
        return false;
    if (!static_cast<VerifiedOwnedAcquisition *>(acquisition.get())->RetireGeneration())
        return false;
    auto replacement = std::make_shared<VerifiedOwnedAcquisition>(m_session);
    m_acquisition.store(replacement);
    m_presentation->window = nullptr;
    state = Lifecycle::Initializing;
    if (!m_presentation->state.compare_exchange_strong(state, Lifecycle::Uninitialized)) {
        replacement->RequestStop();
        return false;
    }
    return true;
}
__declspec(noinline) void DevelopmentGraphics::RequestStop() noexcept {
    auto state = m_presentation->state.load();
    while (state != Lifecycle::Stopped && state != Lifecycle::Draining &&
           !m_presentation->state.compare_exchange_weak(state, Lifecycle::Draining)) {
    }
    Backend().RequestStop();
    m_acquisition.load()->RequestStop();
}
bool DevelopmentGraphics::Stop(DWORD timeoutMs) {
    RequestStop();
    if (Runtime::InsidePresent())
        return false; // a callback cannot wait for itself
    std::unique_lock lock(m_control, std::try_to_lock);
    if (!lock.owns_lock())
        return false;
    const auto acquisition = m_acquisition.load();
    const auto owner = acquisition->CleanupOwner();
    if (owner && owner != GetCurrentThreadId())
        return false; // owner finishes at its next inert Present
    if (!acquisition->Stop(timeoutMs))
        return false;
    m_presentation->state = Lifecycle::Stopped;
    return true;
}
namespace {
bool Script(void *) noexcept {
    auto &scheduler = runtime::ScriptScheduler::Instance();
    if (!runtime::NativeRuntime::Instance().Production().AdmitsModule(scheduler.CurrentModule()))
        return false;
    return scheduler.IsExecutingScript() && scheduler.CurrentFunctionBelongsToModule(scheduler.CurrentModule());
}
} // namespace
__declspec(noinline) DevelopmentGraphics &DevelopmentGraphicsInstance() {
    // Survives CRT teardown and pinned-ASI DllMain unregistration. Empty policy
    // cannot authorize live Present; no acquisition provider is fabricated.
    static auto *instance = new DevelopmentGraphics({Script, nullptr}, {});
    return *instance;
}
} // namespace scripthookv_ce::graphics
