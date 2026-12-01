#include "SchedulerHook.h"
#include "ScriptScheduler.h"
#include <mutex>
#include <intrin.h>
namespace scripthookv_ce::runtime {
namespace {
std::mutex installationMutex;
thread_local unsigned depth{};
thread_local std::uintptr_t caller{};
bool WritableSlot(NativeHandler *slot) noexcept {
    const auto address = reinterpret_cast<std::uintptr_t>(slot);
    if (!address || address % alignof(void *) || address > UINTPTR_MAX - sizeof(void *))
        return false;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(slot, &info, sizeof info) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto protection = info.Protect & 0xff;
    if (protection != PAGE_READWRITE && protection != PAGE_WRITECOPY && protection != PAGE_EXECUTE_READWRITE &&
        protection != PAGE_EXECUTE_WRITECOPY)
        return false;
    const auto begin = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
    return info.RegionSize >= sizeof(void *) && address - begin <= info.RegionSize - sizeof(void *);
}
void *Exchange(NativeHandler *slot, NativeHandler replacement, NativeHandler expected) noexcept {
    return InterlockedCompareExchangePointer(reinterpret_cast<void *volatile *>(slot),
                                             reinterpret_cast<void *>(replacement), reinterpret_cast<void *>(expected));
}
} // namespace
SchedulerHook &SchedulerHook::Instance() {
    static SchedulerHook hook;
    return hook;
}
std::uintptr_t SchedulerHook::CurrentCaller() noexcept {
    return caller;
}
bool SchedulerHook::Install(NativeHandler *slot, NativeHandler expected, Validator validator, void *context) noexcept {
    std::lock_guard lock(installationMutex);
    if (Status() != State::Uninstalled || depth || !expected || expected == Callback || !validator ||
        !WritableSlot(slot) || !validator(context))
        return false;
    // Install must occur on the validated game owner, while this program is alive.
    auto &scheduler = ScriptScheduler::Instance();
    if (!scheduler.CanTickOnCurrentThread())
        return false;
    slot_ = slot;
    validator_ = validator;
    context_ = context;
    owner_ = GetCurrentThreadId();
    original_.store(expected, std::memory_order_release);
    state_.store(State::Active, std::memory_order_release);
    if (Exchange(slot, Callback, expected) != reinterpret_cast<void *>(expected)) {
        state_.store(State::Uninstalled, std::memory_order_release);
        return false;
    }
    return true;
}
void SchedulerHook::RequestStop() noexcept {
    auto expected = State::Active;
    state_.compare_exchange_strong(expected, State::Stopping, std::memory_order_acq_rel);
}
bool SchedulerHook::RestoreSlot() noexcept {
    // Do not overwrite another hook. DLL/configuration remain resident on conflict.
    if (!validator_(context_) || !WritableSlot(slot_) ||
        Exchange(slot_, original_.load(), Callback) != reinterpret_cast<void *>(Callback)) {
        state_.store(State::Conflict, std::memory_order_release);
        return false;
    }
    if (!ScriptScheduler::Instance().ReleaseOwner()) {
        state_.store(State::Conflict, std::memory_order_release);
        return false;
    }
    state_.store(State::Removed, std::memory_order_release);
    return true;
}
bool SchedulerHook::RemoveOnOwner() noexcept {
    RequestStop();
    if (Status() == State::Removed)
        return true;
    if (Status() != State::Stopping || GetCurrentThreadId() != owner_ || depth)
        return false;
    auto &scheduler = ScriptScheduler::Instance();
    scheduler.Shutdown();
    if (scheduler.HasScripts())
        return false;
    return RestoreSlot();
}
void SchedulerHook::Callback(void *nativeContext) {
    auto &hook = Instance();
    const auto original = hook.original_.load(std::memory_order_acquire);
    if (!original)
        return; // Only possible before a successful installation.
    struct Depth {
        std::uintptr_t previous;
        explicit Depth(std::uintptr_t site) : previous(caller) {
            ++depth;
            caller = site;
        }
        ~Depth() {
            caller = previous;
            --depth;
        }
    } scope(reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
    // Same x64 native ABI; compiler supplies shadow space, alignment, nonvolatile
    // register preservation and unwind metadata. Pass the identical context.
    original(nativeContext);
    const auto state = hook.Status();
    if (depth != 1 || GetCurrentThreadId() != hook.owner_ || (state != State::Active && state != State::Stopping))
        return;
    auto &scheduler = ScriptScheduler::Instance();
    if (state == State::Stopping) {
        scheduler.Shutdown();
        if (!scheduler.HasScripts())
            hook.RestoreSlot();
        return;
    }
    if (!hook.validator_(hook.context_))
        return;
    // No GTA TLS writes: the interpreter/wrapper already established this context.
    // Contain C++ failures from ScriptHookVCE; original execution has already completed.
    try {
        scheduler.Tick();
        hook.accepted_.fetch_add(1);
    } catch (...) {
        hook.RequestStop();
    }
}
} // namespace scripthookv_ce::runtime
