#pragma once
#include "DevelopmentGraphics.h"
namespace scripthookv_ce::graphics {
// Concrete normal-COM call bridge for an independently installed call-site
// redirection. This class DOES NOT install, authorize or restore executable
// patches. In particular, Bind is not permission to patch GTA's code.
// Entry code/records are pinned for process lifetime; stopped entries remain
// ordinary forwarders. Only owner-thread Stop releases the graphics service.
class PresentBoundaryBridge final {
    struct Record;
    Record *m_record{};
    template <std::size_t> static HRESULT STDMETHODCALLTYPE PresentEntry(IDXGISwapChain *, UINT, UINT);
    template <std::size_t>
    static HRESULT STDMETHODCALLTYPE ResizeEntry(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
    static HRESULT DispatchPresent(Record &, void *, IDXGISwapChain *, UINT, UINT);
    static HRESULT DispatchResize(Record &, void *, IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
    static void StopAdmission(Record &) noexcept;

  public:
    enum class Phase {
        Unbound,
        Recreating,
        Active,
        Presenting,
        Resetting,
        DeviceLost,
        Stopping,
        Stopped
    };
    // Thread-affine outer transaction: hold across ALL reset preparation,
    // ResizeBuffers and completion, not just the COM call. No GTA binding is
    // authorized until every destructive engine path has this exclusion.
    class ResetScope final {
        struct Impl;
        std::unique_ptr<Impl> m_impl;

      public:
        explicit ResetScope(PresentBoundaryBridge &);
        ~ResetScope();
        ResetScope(const ResetScope &) = delete;
        ResetScope &operator=(const ResetScope &) = delete;
        bool Accepted() const noexcept;
        bool Complete(HRESULT) noexcept;
    };
    using Present = PresentAdapter::Forward;
    using Resize = PresentAdapter::ResizeForward;
    PresentBoundaryBridge() = default;
    PresentBoundaryBridge(const PresentBoundaryBridge &) = delete;
    PresentBoundaryBridge &operator=(const PresentBoundaryBridge &) = delete;
    ~PresentBoundaryBridge() {
        RequestStop();
    }
    // Both returns must be independently authenticated by the installation
    // provider. This merely checks image mapping; it is NOT that proof.
    bool Bind(std::shared_ptr<DevelopmentGraphics>, void *presentReturn, void *resizeReturn);
    Present PresentAddress() const noexcept;
    Resize ResizeAddress() const noexcept;
    Phase CurrentPhase() const noexcept;
    void RequestStop() noexcept;
    bool Stop(DWORD timeoutMs);
};
} // namespace scripthookv_ce::graphics
