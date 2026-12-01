#pragma once
#include "PresentAdapter.h"
#include "AsiGraphicsBridge.h"
namespace scripthookv_ce::graphics {
enum class TargetSafety {
    Clean,
    SameModuleBranch,
    ForeignImageDetour,
    PrivateHeapDetour,
    Invalid
};
TargetSafety AssessTargetSafety(void *functionAddress, HMODULE expectedModule = nullptr) noexcept;

extern std::atomic<bool> g_processTerminating;
void SetProcessTerminating(bool terminating = true) noexcept;
bool IsProcessTerminating() noexcept;

// Isolated object-vtable interception, NOT a processwide machine-code detour.
// Requires a caller-owned strong COM reference and an independently verified
// COMPLETE vtable extent supplied by the acquisition provider.
struct HookProof {
    DWORD owner{};
    std::size_t slots{};
    bool (*verify)(IDXGISwapChain *, void *const *, std::size_t) noexcept {};
    HMODULE forwardImage{};
};
struct GraphicsSession final {
    AsiGraphicsBridge asi;
    std::shared_ptr<void> policyLifetime; // retain admission context during rundown
    PresentAdapter adapter;
    GraphicsSession(Admission script, PresentPolicy policy) : asi(script), adapter(asi.backend, policy) {}
};
class SwapChainHook final {
    std::atomic<unsigned> m_slot{~0u};

  public:
    SwapChainHook() = default;
    SwapChainHook(const SwapChainHook &) = delete;
    SwapChainHook &operator=(const SwapChainHook &) = delete;
    enum class Removal {
        Restored,
        Conflict,
        Busy,
        NotInstalled
    };
    ~SwapChainHook() {
        RequestStop();
    } // abandoned handles fail closed; no foreign-thread GPU destruction
    bool Install(IDXGISwapChain *, std::shared_ptr<GraphicsSession>, HookProof);
    static bool ImmutableModuleTable(IDXGISwapChain *, void *const *, std::size_t) noexcept;
    void RequestStop() noexcept;
    // An accepted caller stops/restores but returns Busy instead of self-waiting.
    Removal RestoreAndDrain(DWORD timeoutMs);
    bool ReleaseOnOwner();
    // Closes admission immediately; Busy/conflict/foreign-owner returns false.
    // Retry on the owner after drain. Retains session CPU textures/registrations.
    bool RetireGenerationOnOwner();
    unsigned Generation() const noexcept {
        return m_slot == ~0u ? 0 : m_slot.load() + 1;
    }
    bool Installed() const;
    DWORD CleanupOwner() const;
};
} // namespace scripthookv_ce::graphics
