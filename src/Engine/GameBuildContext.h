#pragma once
#include <cstdint>
#include <array>
namespace scripthookv_ce::game {
// Consumers receive const pointers; publication owns this value until exit.
struct GameBuildContext {
    std::uintptr_t base{}, tick{}, wrapper{}, vtable{}, tickSlot{}, programLookup{}, programTable{};
    std::uintptr_t dispatchReturn{}, nativeReturn{}, timerEntry{}, timerBody{}, timerValue{};
    std::uintptr_t registrationTable{}, scriptPool{}, tlsIndex{}, globals{}, activeScript{};
    std::uintptr_t tlsActive{}, tlsFlag{}, programHash{}, programNatives{}, programNativeCount{};
    unsigned build{};
    std::uintptr_t gameState{}, networkProgress{}, networkObject{}, sessionStateOffset{};
    std::array<std::uintptr_t, 6> reservedCompatibilityEntries{};
    struct CodeRange {
        std::uint32_t rva{}, size{};
    };
    std::array<CodeRange, 96> codeRanges{};
    unsigned codeRangeCount{};
    std::uintptr_t inputWindowSlot{}; // Optional, independently verified Blade HWND binding.
    std::uintptr_t frameCounter{};    // Optional GET_FRAME_COUNT data; not presentation/FPS.
    bool ContainsCode(std::uintptr_t address) const noexcept {
        if (!base || address < base || codeRangeCount > codeRanges.size())
            return false;
        const auto rva = address - base;
        for (unsigned i = 0; i < codeRangeCount; ++i)
            if (rva >= codeRanges[i].rva && rva - codeRanges[i].rva < codeRanges[i].size)
                return true;
        return false;
    }
};
} // namespace scripthookv_ce::game
