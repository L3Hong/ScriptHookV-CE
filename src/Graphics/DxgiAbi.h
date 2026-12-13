#pragma once
#include <cstddef>
namespace scripthookv_ce::graphics {
struct DxgiSlots {
    std::size_t count, present, resize;
};
DxgiSlots BaseSwapChainSlots() noexcept;
std::size_t SwapChainInterfaceSlots(unsigned version) noexcept;
} // namespace scripthookv_ce::graphics
