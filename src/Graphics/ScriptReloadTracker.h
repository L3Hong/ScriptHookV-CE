#pragma once
#include <cstdint>
namespace scripthookv_ce::graphics {
// Called only for a successfully installed, validated program binding on its
// existing bootstrap owner. No polling, WAIT count, frame clock or old-pointer
// dereference. Keep identity across temporary program unavailability.
class ScriptReloadTracker {
    std::uintptr_t program{};
    const void *slot{};
    const void *thread{};
    std::uint32_t id{};
    bool initialized{};

  public:
    bool Installed(std::uintptr_t nextProgram, const void *nextSlot, const void *nextThread,
                   std::uint32_t nextId) noexcept {
        const bool changed =
            initialized && (program != nextProgram || slot != nextSlot || thread != nextThread || id != nextId);
        program = nextProgram;
        slot = nextSlot;
        thread = nextThread;
        id = nextId;
        initialized = true;
        return changed;
    }
};
} // namespace scripthookv_ce::graphics
