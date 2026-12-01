#pragma once
#include "GraphicsAcquisition.h"
namespace scripthookv_ce::graphics {
enum class Lifecycle {
    Uninitialized,
    Initializing,
    Active,
    Draining,
    Stopped
};
// One session across explicitly retired owned generations. No raw GTA pointer acquisition, TLS writes,
// dummy device, code detour or DllMain hook installation lives in this service.
// ConfigureOwned requires an already-owned reference from a verified provider.
class DevelopmentGraphics final {
    std::mutex m_control;
    struct Presentation {
        PresentPolicy provider;
        std::atomic<HWND> window{};
        DWORD windowThread{};
        std::atomic<Lifecycle> state{Lifecycle::Uninitialized};
        explicit Presentation(PresentPolicy p) : provider(p) {}
    };
    std::shared_ptr<Presentation> m_presentation;
    std::shared_ptr<GraphicsSession> m_session;
    std::atomic<std::shared_ptr<GraphicsAcquisition>> m_acquisition;
    static bool AdmitPresent(void *, IDXGISwapChain *, DWORD) noexcept;
    static std::uint64_t Epoch(void *) noexcept;

  public:
    explicit DevelopmentGraphics(Admission script, PresentPolicy presentation);
    ~DevelopmentGraphics() {
        RequestStop();
    } // session/context survive unfinished rundown
    Runtime &Backend() noexcept {
        return m_session->asi.backend;
    }
    AsiGraphicsBridge &Plugins() noexcept {
        return m_session->asi;
    }
    Lifecycle State() const noexcept {
        return m_presentation->state.load(std::memory_order_acquire);
    }
    bool ConfigureOwned(IDXGISwapChain *, HWND, HookProof);
    bool RetireOwnedGeneration();
    bool ConfigureApplicationOwned(const ApplicationGraphicsObjects &, ApplicationPresentationSource);
    CooperativeOwnedAcquisition *ApplicationAcquisition() noexcept {
        const auto acquisition = m_acquisition.load();
        return acquisition && acquisition->Kind() == AcquisitionKind::CooperativeApplication
                   ? static_cast<CooperativeOwnedAcquisition *>(acquisition.get())
                   : nullptr;
    }
    bool ConfigurePresentation(PresentPolicy);
    void RequestDeviceReset() noexcept {
        m_session->adapter.RequestDeviceReset();
    }
    bool RequestDeviceResetDrain() noexcept {
        return m_session->adapter.RequestDeviceResetDrain();
    }
    bool BeginDeviceResetExclusion() {
        return m_session->adapter.BeginDeviceResetExclusion();
    }
    bool EndDeviceResetExclusion() noexcept {
        return m_session->adapter.EndDeviceResetExclusion();
    }
    void RequestStop() noexcept;
    bool Stop(DWORD timeoutMs);
};
// Single registry shared by SDK exports and loader admission. Presentation
// policy deliberately denies until a verified live provider is implemented.
DevelopmentGraphics &DevelopmentGraphicsInstance();
} // namespace scripthookv_ce::graphics
