#pragma once
#include "PresentAdapter.h"
#include <memory>
#include <atomic>
namespace scripthookv_ce::graphics {
struct DxgiTargetEvidence;
struct PresentNotificationFault {
    DWORD thread{}, exceptionCode{};
    std::uintptr_t exceptionAddress{}, receiver{}, presentEntry{};
    unsigned step{}; // 1: retaining receiver, 2: callback, 3: releasing receiver
};
struct PresentCapturePolicy {
    bool (*admit)(void *, std::uintptr_t, IDXGISwapChain *, UINT) noexcept {};
    void (*captured)(void *, IDXGISwapChain *){};
    void (*fault)(void *) noexcept {};
    void *context{};
    void (*exception)(void *, const PresentNotificationFault &) noexcept {};
};
// One bounded bootstrap at a verified shared implementation table slot.
// It never dispatches plugins. Foreign/retired calls forward the pinned original.
class PresentCapture final {
    std::atomic<unsigned> index_{~0u};

  public:
    ~PresentCapture() {
        RequestStop();
    }
    // Serialize control methods (the activation controller does this).
    // Callback context must remain alive until RestoreAndDrain completes.
    enum class Removal {
        NotInstalled,
        Restored,
        Busy,
        Conflict
    };
    bool Install(PresentAdapter::Forward *slot, PresentAdapter::Forward expected, HMODULE image, PresentCapturePolicy);
    void RequestStop() noexcept;
    // Only the selected synchronous notification can retire its bootstrap.
    // Does not wait for itself; stale entries keep their pinned forwarder.
    bool RestoreForHandoff() noexcept;
    Removal RestoreAndDrain(DWORD timeout);
    unsigned Captures() const noexcept;
};
// Exact archived DXGI implementation; no dummy-device address inference.
bool VerifiedDxgiPresentSlot(PresentAdapter::Forward *&slot, PresentAdapter::Forward &original, HMODULE &image,
                             DxgiTargetEvidence *evidence = nullptr, IDXGISwapChain *receiver = nullptr) noexcept;
} // namespace scripthookv_ce::graphics
