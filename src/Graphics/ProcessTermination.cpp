#include "SwapChainHook.h"

namespace scripthookv_ce::graphics {
std::atomic<bool> g_processTerminating{false};
void SetProcessTerminating(bool terminating) noexcept {
    g_processTerminating.store(terminating, std::memory_order_release);
}
bool IsProcessTerminating() noexcept {
    return g_processTerminating.load(std::memory_order_acquire);
}
} // namespace scripthookv_ce::graphics
