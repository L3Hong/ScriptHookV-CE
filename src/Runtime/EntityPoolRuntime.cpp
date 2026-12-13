#include "EntityPoolRuntime.h"
#include "../Engine/EntityPoolProfile3889.h"
#include <optional>
#include <new>
namespace scripthookv_ce::runtime {
extern "C" __declspec(dllexport) unsigned ScriptHookVCEProductionPoolsV1() noexcept {
    return 1;
}
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
namespace {
struct WindowsBinding {
    std::optional<development_pools3889::WindowsWaitAccess> access;
    std::optional<development_pools3889::Backend> backend;
    bool configured{}, disabled{};
    const game::GameBuildContext *context{};
    development_pools3889::WaitOperations operations{};
};
WindowsBinding &WindowsState() noexcept {
    // Pinned ASI detach can occur after CRT teardown. Match the existing
    // scheduler's pinned-storage policy; no backend/adapter destructor at atexit.
    alignas(WindowsBinding) static thread_local unsigned char storage[sizeof(WindowsBinding)];
    static thread_local auto *const state = ::new (storage) WindowsBinding;
    return *state;
}
} // namespace
development_pools3889::Backend *DevelopmentEntityPools() noexcept {
    auto &binding = WindowsState();
    // Select owner-local storage only. Backend::Open performs full fresh
    // admission before touching engine/output memory; repeating Ready() here
    // added an entire capture with no intervening engine operation.

    if (binding.disabled || !binding.backend) {
        return nullptr;
    }

    return &*binding.backend;
}
bool ConfigureWindowsDevelopmentPools(const game::GameBuildContext *context,
                                      development_pools3889::WaitOperations ops) noexcept {
    auto &binding = WindowsState();
    if (binding.disabled || !context || context->build != 3889 || !context->base ||
        context->base > UINTPTR_MAX - game::legacy3889::ImageSize || !ops.capture || !ops.current || !ops.fault)
        return false;
    // A new WAIT generation can publish the same immutable configuration again.
    // Never reconstruct/reset a backend that quarantined a conversion failure.
    if (binding.configured)
        return binding.context == context && binding.operations.capture == ops.capture &&
               binding.operations.current == ops.current && binding.operations.fault == ops.fault &&
               binding.operations.context == ops.context && binding.operations.evidence == ops.evidence;
    binding.access.emplace(context, ops);
    if (!binding.access->ValidateBinding()) {
        binding.access.reset();
        return false;
    }
    binding.configured = true;
    binding.context = context;
    binding.operations = ops;
    binding.backend.emplace(*binding.access, context->base, true);
    binding.access->ProtectBackend(&binding, sizeof binding);
    return true;
}
void DisableWindowsDevelopmentPools() noexcept {
    // Owner-local teardown. Calls also fail Current() on gate/epoch/turn changes.
    // Objects remain until owner exit; no dangling binding during script drain.
    WindowsState().disabled = true;
}
#endif
checked_pools::State EntityPoolProductionState() noexcept {
    auto &binding = WindowsState();
    if (binding.disabled)
        return checked_pools::State::Stopped;
    return binding.backend && binding.access->Ready() ? checked_pools::State::Ready
                                                      : checked_pools::State::BlockedLifetime;
}
} // namespace scripthookv_ce::runtime
