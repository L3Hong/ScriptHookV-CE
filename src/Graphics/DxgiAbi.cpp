// Derive slots from the installed Windows SDK C COM layout, not GTA offsets.
#define CINTERFACE
#include <windows.h>
#include <dxgi1_6.h>
#include "DxgiAbi.h"
namespace scripthookv_ce::graphics {
DxgiSlots BaseSwapChainSlots() noexcept {
    static_assert(offsetof(IDXGISwapChainVtbl, Present) == 8 * sizeof(void *));
    static_assert(offsetof(IDXGISwapChainVtbl, ResizeBuffers) == 13 * sizeof(void *));
    return {sizeof(IDXGISwapChainVtbl) / sizeof(void *), offsetof(IDXGISwapChainVtbl, Present) / sizeof(void *),
            offsetof(IDXGISwapChainVtbl, ResizeBuffers) / sizeof(void *)};
}
std::size_t SwapChainInterfaceSlots(unsigned version) noexcept {
    switch (version) {
    case 1:
        return sizeof(IDXGISwapChain1Vtbl) / sizeof(void *);
    case 2:
        return sizeof(IDXGISwapChain2Vtbl) / sizeof(void *);
    case 3:
        return sizeof(IDXGISwapChain3Vtbl) / sizeof(void *);
    case 4:
        return sizeof(IDXGISwapChain4Vtbl) / sizeof(void *);
    default:
        return sizeof(IDXGISwapChainVtbl) / sizeof(void *);
    }
}
} // namespace scripthookv_ce::graphics
