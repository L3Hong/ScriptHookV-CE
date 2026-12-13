#include "PresentAdapter.h"
#include "../Engine/GameBuildProfile3889.h"
#include <optional>
namespace scripthookv_ce::graphics {
PresentAdapter::PresentAdapter(Runtime &runtime, PresentPolicy policy) : m_runtime(runtime), m_policy(policy) {
    m_staticIdentityVerified = policy.fingerprint == game::legacy3889::Fingerprint &&
        policy.version == game::legacy3889::FileVersion;
}
bool PresentAdapter::ConfigurePolicy(PresentPolicy policy) {
    std::lock_guard guard(m_mutex);
    if (m_active || m_resetActive || m_resetPending || m_owner || m_state.chain || m_stopped || m_stopRequested.load())
        return false;
    if (policy.fingerprint != game::legacy3889::Fingerprint || policy.version != game::legacy3889::FileVersion)
        return false;
    m_policy = policy;
    m_staticIdentityVerified = true;
    return true;
}
bool PresentAdapter::Admitted(const PresentPolicy &policy, IDXGISwapChain *chain) const noexcept {
    return !m_stopRequested.load(std::memory_order_acquire) && chain &&
           m_staticIdentityVerified &&
           policy.admit && policy.epoch && policy.epoch(policy.context) &&
           policy.admit(policy.context, chain, GetCurrentThreadId());
}
bool PresentAdapter::Invalidate(State &state) {
    state.ready = false;
    m_runtime.EnablePresent(false);
    const bool released = m_runtime.ReleaseDeviceResources();
    state.context.Reset();
    state.device.Reset();
    state.chain.Reset();
    return released;
}
bool PresentAdapter::Bind(State &state, IDXGISwapChain *chain) {
    if (state.chain.Get() == chain) return state.device != nullptr;
    if (state.chain)
        Invalidate(state);
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    if (FAILED(chain->GetDevice(IID_PPV_ARGS(&device))) || FAILED(device->GetDeviceRemovedReason()))
        return false;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    if (!context || context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)
        return false;
    m_owner = GetCurrentThreadId();
    state.chain = chain;
    state.device = device;
    state.context = context;
    return true;
}
HRESULT PresentAdapter::Present(IDXGISwapChain *chain, UINT sync, UINT flags, Forward forward,
                                std::uint32_t now) noexcept {
    if (!chain || !forward)
        return E_INVALIDARG;
    if (!m_stopRequested.load(std::memory_order_acquire) && !m_runtime.HasRequestedWork(now)) {
        const auto result = forward(chain, sync, flags);
        if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) RequestStop();
        return result;
    }
    // Caller/hook owns the receiver on entry. Retain it through every original
    // call, including bypass/reentry, independently of adapter-state cleanup.
    Microsoft::WRL::ComPtr<IDXGISwapChain> retained = chain;
    const auto original = [&]() noexcept { return forward(chain, sync, flags); };
    std::optional<ApplicationFrame> frame;
    try {
        frame.emplace(*this, chain, flags, now);
    } catch (...) {
        RequestStop();
    }
    const HRESULT result = original(); // exactly once; no frame owns forwarding
    if (frame)
        frame->Complete(result);
    return result;
}
PresentAdapter::ApplicationFrame::ApplicationFrame(PresentAdapter &value, IDXGISwapChain *receiver, UINT flags,
                                                   std::uint32_t now)
    : adapter(value), lease(value), chain(receiver) {
    {
        std::unique_lock guard(adapter.m_mutex, std::try_to_lock);
        // No policy, COM or plugin call under this lock. Reentry and foreign
        // entries bypass state work and forward after leaving this scope.
        if (guard.owns_lock() && !adapter.m_active && !adapter.m_resetActive && !adapter.m_resetPending &&
            !adapter.m_stopped && !adapter.m_stopRequested.load() && !(flags & DXGI_PRESENT_TEST) &&
            (!adapter.m_owner || adapter.m_owner == GetCurrentThreadId()))
            lease.BeginLocked();
    }
    if (!lease.active || !adapter.Admitted(lease.policy, chain.Get()))
        return;
    admitted = true;
    auto &state = lease.state;
    const auto &policy = lease.policy;
    try {
        const auto epoch = policy.epoch(policy.context);
        // Provider lifecycle changes invalidate IDs; ordinary device/chain
        // replacement preserves them. Neither transition touches the hook.
        if (state.epoch && state.epoch != epoch) {
            adapter.Invalidate(state);
            adapter.m_runtime.ReloadTextures();
        }
        state.epoch = epoch;
        const auto revision = adapter.m_resetRevision.load(std::memory_order_acquire);
        if (state.resetRevision != revision) {
            adapter.Invalidate(state);
            state.resetRevision = revision;
        }
        bound = adapter.Bind(state, chain.Get());
        const auto work = adapter.m_runtime.Work(now);
        if (bound && state.ready && work == Runtime::FrameWork::CallbacksOnly) {
            adapter.m_runtime.DispatchIsolated(state.device.Get(), state.context.Get(), chain.Get(), flags);
        } else if (bound && state.ready && work == Runtime::FrameWork::Required) {
            Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer;
            Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
            if (SUCCEEDED(chain->GetBuffer(0, IID_PPV_ARGS(&buffer))) &&
                SUCCEEDED(state.device->CreateRenderTargetView(buffer.Get(), nullptr, &target)))
                adapter.m_runtime.Render(state.context.Get(), target.Get(), now, chain.Get(), flags);
            // No back-buffer/view references survive the real Present/Resize.
        }
    } catch (...) {
        state.ready = false;
        adapter.m_runtime.EnablePresent(false);
    }
}
PresentAdapter::ApplicationFrame::~ApplicationFrame() {
    if (admitted && !completed)
        adapter.RequestStop();
}
void PresentAdapter::ApplicationFrame::Complete(HRESULT result) noexcept {
    if (completed)
        return;
    completed = true;
    if (!admitted)
        return;
    auto &state = lease.state;
    const auto &policy = lease.policy;
    try {
        const auto revision = adapter.m_resetRevision.load(std::memory_order_acquire);
        if (adapter.m_stopRequested.load() || policy.epoch(policy.context) != state.epoch ||
            state.resetRevision != revision || result == DXGI_ERROR_DEVICE_REMOVED ||
            result == DXGI_ERROR_DEVICE_RESET) {
            adapter.Invalidate(state);
            state.resetRevision = revision;
        } else if (bound && SUCCEEDED(result)) {
            // Original Blade prepares resources after the real Present.
            if (adapter.m_runtime.ResourcesRequested())
                state.ready = adapter.m_runtime.Pump(state.device.Get());
            else state.ready = true;
            adapter.m_runtime.EnablePresent(state.ready);
        }
    } catch (...) {
        adapter.Invalidate(state);
    }
}
PresentAdapter::ApplicationResize::ApplicationResize(PresentAdapter &value, IDXGISwapChain *receiver)
    : adapter(value), lease(value), chain(receiver) {
    {
        std::unique_lock guard(adapter.m_mutex, std::try_to_lock);
        if (guard.owns_lock() && !adapter.m_active && !adapter.m_resetPending && !adapter.m_stopped &&
            !adapter.m_stopRequested.load() && (!adapter.m_owner || adapter.m_owner == GetCurrentThreadId()) &&
            (!adapter.m_state.chain || adapter.m_state.chain.Get() == receiver))
            lease.BeginLocked();
    }
    if (!lease.active || !adapter.Admitted(lease.policy, receiver)) {
        adapter.RequestStop();
        return;
    }
    admitted = true;
    lease.state.ready = false;
    adapter.m_runtime.EnablePresent(false);
}
PresentAdapter::ApplicationResize::~ApplicationResize() {
    if (admitted && !completed)
        adapter.RequestStop();
}
void PresentAdapter::ApplicationResize::Complete(HRESULT result) noexcept {
    if (completed)
        return;
    completed = true;
    if (!admitted)
        return;
    try {
        if (!adapter.Admitted(lease.policy, chain.Get()) || result == DXGI_ERROR_DEVICE_REMOVED ||
            result == DXGI_ERROR_DEVICE_RESET)
            adapter.Invalidate(lease.state);
    } catch (...) {
        adapter.RequestStop();
    }
}
HRESULT PresentAdapter::Resize(IDXGISwapChain *chain, UINT count, UINT width, UINT height, DXGI_FORMAT format,
                               UINT flags, ResizeForward forward) noexcept {
    if (!chain || !forward)
        return E_INVALIDARG;
    std::optional<ApplicationResize> resize;
    try {
        resize.emplace(*this, chain);
    } catch (...) {
        RequestStop();
    }
    const HRESULT result = forward(chain, count, width, height, format, flags);
    if (resize)
        resize->Complete(result);
    return result;
}
bool PresentAdapter::BeforeResize(IDXGISwapChain *chain) {
    Lease lease(*this);
    {
        std::lock_guard guard(m_mutex);
        if (m_active || m_resetPending || m_stopped || m_stopRequested.load() || m_state.chain.Get() != chain ||
            m_owner != GetCurrentThreadId())
            return false;
        lease.BeginLocked();
    }
    if (!Admitted(lease.policy, chain))
        return false;
    lease.state.ready = false;
    m_runtime.EnablePresent(false);
    return true;
}
bool PresentAdapter::Shutdown() {
    RequestStop();
    Lease lease(*this);
    {
        std::lock_guard guard(m_mutex);
        if (m_active || m_resetActive || (m_owner && m_owner != GetCurrentThreadId()))
            return false;
        lease.BeginLocked();
        m_stopped = true;
        m_resetPending = false;
    }
    Invalidate(lease.state);
    return m_runtime.Shutdown();
}
bool PresentAdapter::RetireGeneration(IDXGISwapChain *chain) {
    Lease lease(*this);
    {
        std::lock_guard guard(m_mutex);
        if (m_active || m_resetActive || m_resetPending || m_stopped || m_stopRequested.load() ||
            (m_owner && m_owner != GetCurrentThreadId()) || (m_state.chain && m_state.chain.Get() != chain))
            return false;
        lease.BeginLocked();
    }
    // Only GPU/device bindings retire. SDK registrations, CPU images and IDs
    // belong to the session and remain available for the next owned generation.
    Invalidate(lease.state);
    m_owner = 0;
    return true;
}
bool PresentAdapter::RequestDeviceResetDrain() noexcept {
    std::lock_guard guard(m_mutex);
    if (m_resetActive || m_stopped || m_stopRequested.load())
        return false;
    m_resetPending = true;
    return true;
}
bool PresentAdapter::BeginDeviceResetExclusion() {
    Lease lease(*this);
    {
        std::lock_guard guard(m_mutex);
        if (m_active || m_resetActive || m_stopped || m_stopRequested.load())
            return false;
        // GPU retirement belongs to the bound render owner. A foreign caller
        // may request closure but cannot complete the two-phase preparation.
        if (m_resetPending && m_owner && m_owner != GetCurrentThreadId())
            return false;
        m_resetActive = true;
        m_resetOwner = GetCurrentThreadId();
        if (m_resetPending) {
            m_resetPending = false;
            lease.BeginLocked();
        }
    }
    RequestDeviceReset();
    if (lease.active) {
        if (!Invalidate(lease.state)) {
            RequestStop();
            std::lock_guard guard(m_mutex);
            m_resetActive = false;
            m_resetOwner = 0;
            return false;
        }
        lease.state.resetRevision = m_resetRevision.load(std::memory_order_acquire);
    }
    return true;
}
bool PresentAdapter::EndDeviceResetExclusion() noexcept {
    std::lock_guard guard(m_mutex);
    if (!m_resetActive || m_resetOwner != GetCurrentThreadId())
        return false;
    m_resetActive = false;
    m_resetOwner = 0;
    return true;
}
} // namespace scripthookv_ce::graphics
