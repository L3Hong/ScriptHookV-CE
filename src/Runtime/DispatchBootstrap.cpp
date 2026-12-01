#include "DispatchBootstrap.h"
#include "ScriptScheduler.h"
#include <intrin.h>
#include <mutex>
#include <cstring>
namespace scripthookv_ce::runtime {
namespace {
std::mutex armMutex;
thread_local unsigned dispatchDepth{}, waitDepth{};
thread_local void *dispatchThread{};
thread_local std::uintptr_t waitCaller{};
thread_local bool validatedTurn{};
thread_local std::size_t validatedGeneration{16};
thread_local const char *nativeFailure = "NoValidatedTurn";
thread_local std::uint64_t dispatchSerial{}, lastScheduledDispatch{};
thread_local std::uint64_t turnSequence{}, nativeTurn{};
bool Writable(void *slot) noexcept {
    auto address = reinterpret_cast<std::uintptr_t>(slot);
    MEMORY_BASIC_INFORMATION info{};
    if (!address || address % 8 || !VirtualQuery(slot, &info, sizeof info) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    auto protection = info.Protect & 0xff;
    return protection == PAGE_READWRITE || protection == PAGE_WRITECOPY;
}
template <class Function> bool Swap(Function *slot, Function expected, Function replacement) noexcept {
    if (!Writable(slot))
        return false;
    return InterlockedCompareExchangePointer(reinterpret_cast<void *volatile *>(slot),
                                             reinterpret_cast<void *>(replacement),
                                             reinterpret_cast<void *>(expected)) == reinterpret_cast<void *>(expected);
}
// Only the aligned vtable slot is written; image-copy execution permission and
// exact original page protection are preserved by the shared swap helper.
bool SwapTick(DispatchBootstrap::Tick *slot, DispatchBootstrap::Tick expected, DispatchBootstrap::Tick replacement,
              const DispatchBootstrap::Operations &operations, DWORD originalProtection) noexcept {
    return bootstrap3889::SwapTick(reinterpret_cast<void **>(slot), reinterpret_cast<void *>(expected),
                                   reinterpret_cast<void *>(replacement), operations.diagnostic, operations.context,
                                   operations.imageBase, {}, originalProtection);
}
bool Same(const DispatchBootstrap::Binding &a, const DispatchBootstrap::Binding &b) {
    return a.slot == b.slot && a.program == b.program && a.thread == b.thread && a.id == b.id;
}
} // namespace
DispatchBootstrap &DispatchBootstrap::Instance() {
    static DispatchBootstrap hook;
    return hook;
}
void DispatchBootstrap::Notify(const char *text) noexcept {
    if (operations_.event)
        operations_.event(operations_.context, text);
}
bool DispatchBootstrap::Arm(Tick *slot, Tick expected, Operations operations) noexcept {
    std::lock_guard lock(armMutex);
    auto reject = [&](const char *branch, const char *reason) {
        bootstrap3889::Diagnostic d{};
        d.branch = branch;
        d.reason = reason;
        d.base = operations.imageBase;
        d.address = d.slot = reinterpret_cast<std::uintptr_t>(slot);
        d.expected = reinterpret_cast<std::uintptr_t>(expected);
        d.bootstrapState = static_cast<unsigned>(Status());
        bootstrap3889::Emit(operations.diagnostic, operations.context, d);
        return false;
    };
    if (Status() != State::Empty)
        return reject("Arm.State", "AlreadyConfigured");
    if (!slot)
        return reject("Arm.Slot", "NullSlot");
    if (reinterpret_cast<std::uintptr_t>(slot) % 8)
        return reject("Arm.Alignment", "MisalignedSlot");
    if (!expected)
        return reject("Arm.Original", "NullOriginal");
    if (expected == Callback)
        return reject("Arm.Original", "RecursiveOriginal");
    if (!operations.entry)
        return reject("Arm.Entry", "MissingOperation");
    if (!operations.find)
        return reject("Arm.Find", "MissingOperation");
    if (!operations.validateContext)
        return reject("Arm.ValidateContext", "MissingOperation");
    if (!operations.alive)
        return reject("Arm.Alive", "MissingOperation");
    slot_ = slot;
    original_ = expected;
    operations_ = operations;
    MEMORY_BASIC_INFORMATION originalPage{};
    if (VirtualQuery(slot, &originalPage, sizeof originalPage) && originalPage.State == MEM_COMMIT &&
        originalPage.Type == MEM_IMAGE)
        tickOriginalProtection_ = originalPage.Protect;
    state_.store(State::Armed, std::memory_order_release);
    if (!SwapTick(slot, expected, Callback, operations_, tickOriginalProtection_)) {
        state_.store(State::Conflict);
        return false;
    }
    Notify("Bootstrap.Armed");
    return true;
}
void DispatchBootstrap::Stop(bool drainCurrentTurn) noexcept {
    // A normal deadline drains the current proof; don't revoke its cache halfway
    // through a native. Return expires the token and owner removal closes gate.
    if (!drainCurrentTurn)
        InvalidateNativeValidation();
    if (drainCurrentTurn) {
        unsigned running = 0;
        stopMode_.compare_exchange_strong(running, 1);
    } else
        stopMode_.store(2);
    auto state = Status();
    while ((state == State::Armed || state == State::Active) && !state_.compare_exchange_weak(state, State::Stopping)) {
    }
}
bool DispatchBootstrap::Restore(Generation &generation) noexcept {
    if (!operations_.alive(operations_.context, generation.binding))
        return false;
    return Swap(generation.binding.slot, generation.thunk, generation.binding.original);
}
template <std::size_t Index> void DispatchBootstrap::Wait(void *context) {
    Instance().OnWait(Index, context, reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
}
void DispatchBootstrap::OnWait(std::size_t index, void *context, std::uintptr_t caller) {

    auto &generation = generations_[index];
    struct Depth {
        Depth() {
            ++waitDepth;
        }
        ~Depth() {
            --waitDepth;
        }
    } depth;
    generation.binding.original(context);
    if (waitDepth != 1 || dispatchDepth != 1 || dispatchThread != generation.binding.thread ||
        owner_.load() != GetCurrentThreadId() || Status() != State::Active || active_ != index)
        return;
    if (!generation.first) {
        generation.first = true;
        Notify("Wait.FirstCallback");
    }
    if (!operations_.validateContext(operations_.context, generation.binding, caller))
        return;

    struct TurnScope {
        TurnScope(std::size_t generation) {
            validatedTurn = true;
            validatedGeneration = generation;
            nativeTurn = ++turnSequence;
        }
        ~TurnScope() {
            validatedTurn = false;
            validatedGeneration = 16;
            nativeTurn = 0;
        }
    } turn(index);
    struct CallerScope {
        std::uintptr_t previous;
        CallerScope(std::uintptr_t value) : previous(waitCaller) {
            waitCaller = value;
        }
        ~CallerScope() {
            waitCaller = previous;
        }
    } callerScope(caller);
    if (!generation.validated) {
        generation.validated = true;
        Notify("Wait.ContextValidated");
    }
    lastScheduledDispatch = dispatchSerial;
    try {
        ScriptScheduler::Instance().Tick();
        if (ScriptScheduler::Instance().HasFaults()) {
            Notify("ASI.FaultStop");
            Stop();
        }
    } catch (...) {
        Stop();
    }
}
bool DispatchBootstrap::ValidateWaitCallback() noexcept {

    nativeFailure = "NoValidatedTurn";
    if (!validatedTurn || !waitCaller)
        return false;
    nativeFailure = "BootstrapStopping";
    const auto state = Status();
    if (state != State::Active && !(state == State::Stopping && stopMode_.load() == 1))
        return false;
    nativeFailure = "OwnerOrReentry";
    if (owner_.load() != GetCurrentThreadId() || dispatchDepth != 1 || waitDepth != 1)
        return false;
    nativeFailure = "GenerationChanged";
    if (active_ >= generations_.size() || validatedGeneration != active_)
        return false;
    const auto &generation = generations_[active_];
    if (dispatchThread != generation.binding.thread || !generation.validated)
        return false;

    nativeFailure = "WaitSlotChanged";
    NativeHandler current{};
    SIZE_T copied{};

    if (!ReadProcessMemory(GetCurrentProcess(), generation.binding.slot, &current, sizeof current, &copied) ||
        copied != sizeof current || current != generation.thunk)
        return false;

    nativeFailure = "FreshContextRejected";
    const auto validator = operations_.validateNative ? operations_.validateNative : operations_.validateContext;
    if (!validator(operations_.context, generation.binding, waitCaller))
        return false;
    nativeFailure = "None";
    return true;
}
const char *DispatchBootstrap::NativeFailure() const noexcept {
    return std::strcmp(nativeFailure, "FreshContextRejected") == 0 && operations_.nativeFailure
               ? operations_.nativeFailure(operations_.context)
               : nativeFailure;
}
bool DispatchBootstrap::ValidateExecutingScript() noexcept {
    return ScriptScheduler::Instance().IsExecutingScript() && ValidateWaitCallback();
}
std::uint64_t DispatchBootstrap::NativeTurnId() const noexcept {
    const auto state = Status();
    if (!validatedTurn || !waitCaller || owner_.load() != GetCurrentThreadId() || dispatchDepth != 1 ||
        waitDepth != 1 || active_ != validatedGeneration ||
        (state != State::Active && !(state == State::Stopping && stopMode_.load() == 1)))
        return 0;
    return nativeTurn;
}
std::uint32_t __fastcall DispatchBootstrap::Callback(void *thread, std::uint32_t budget) {
    auto &hook = Instance();
    auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    struct Scope {
        void *previous;
        Scope(void *thread) : previous(dispatchThread) {
            ++dispatchDepth;
            dispatchThread = thread;
        }
        ~Scope() {
            dispatchThread = previous;
            --dispatchDepth;
        }
    } scope(thread);
    if (dispatchDepth == 1)
        ++dispatchSerial;
    const auto state = hook.Status();
    bool eligible = dispatchDepth == 1 &&
                    (state == State::Armed || state == State::Active || state == State::Stopping) &&
                    hook.operations_.entry(hook.operations_.context, thread, caller);
    if (eligible) {
        DWORD expected = 0;
        if (hook.owner_.compare_exchange_strong(expected, GetCurrentThreadId()))
            hook.Notify("Bootstrap.FirstDispatch");
        eligible = hook.owner_.load() == GetCurrentThreadId();
    }
    if (eligible && state == State::Stopping) {
        auto &scheduler = ScriptScheduler::Instance();
        scheduler.Shutdown();
        if (!scheduler.HasScripts() && scheduler.ReleaseOwner()) {
            hook.Notify("Cleanup.FibersDrainedOwnerReleased");
            bool clean = true;
            if (hook.active_ < hook.generations_.size()) {
                clean = hook.Restore(hook.generations_[hook.active_]);
                hook.Notify(clean ? "Cleanup.WaitRestored" : "Cleanup.WaitRestoreRejected");
            } else
                hook.Notify("Cleanup.WaitNotInstalled");
            hook.active_ = hook.generations_.size();
            clean =
                SwapTick(hook.slot_, Callback, hook.original_, hook.operations_, hook.tickOriginalProtection_) && clean;
            hook.state_.store(clean ? State::Removed : State::Conflict);
            hook.Notify(clean ? "Bootstrap.Removed" : "Bootstrap.RemovalConflict");
        }
    } else if (eligible) {
        Binding candidate{};
        const bool found = hook.operations_.find(hook.operations_.context, thread, candidate);
        // A successful empty binding means an unrelated game script: preserve
        // the current WAIT generation rather than treating it as a reload.
        if (found && !candidate.slot)
            return hook.original_(thread, budget);
        if (found && candidate.slot && candidate.original) {
            const bool same =
                hook.active_ < hook.generations_.size() && Same(candidate, hook.generations_[hook.active_].binding);
            if (same) {
                NativeHandler current{};
                SIZE_T done{};
                if (!ReadProcessMemory(GetCurrentProcess(), candidate.slot, &current, sizeof current, &done) ||
                    done != sizeof current || current != hook.generations_[hook.active_].thunk) {
                    hook.Stop();
                    hook.Notify("Wait.ForeignReplacement");
                }
            }
            if (!same) {
                if (hook.active_ < hook.generations_.size()) {
                    // Never write to a program whose lifetime can no longer be proven.
                    hook.Restore(hook.generations_[hook.active_]);
                    hook.active_ = hook.generations_.size();
                    hook.Notify("Program.Reload");
                }
                constexpr std::array<NativeHandler, 16> thunks{
                    Wait<0>, Wait<1>, Wait<2>,  Wait<3>,  Wait<4>,  Wait<5>,  Wait<6>,  Wait<7>,
                    Wait<8>, Wait<9>, Wait<10>, Wait<11>, Wait<12>, Wait<13>, Wait<14>, Wait<15>};
                bool own = false;
                for (auto thunk : thunks)
                    own |= candidate.original == thunk;
                if (hook.used_ == thunks.size() || own) {
                    hook.Stop();
                    hook.Notify("Wait.GenerationRejected");
                } else {
                    auto index = hook.used_++;
                    hook.generations_[index] = {candidate, thunks[index]};
                    if (Swap(candidate.slot, candidate.original, thunks[index])) {
                        hook.active_ = index;
                        auto armed = State::Armed;
                        hook.state_.compare_exchange_strong(armed, State::Active);
                        hook.Notify("Wait.Installed");
                        if (hook.operations_.installed)
                            hook.operations_.installed(hook.operations_.context, candidate);
                    } else {
                        hook.Stop();
                        hook.Notify("Wait.InstallConflict");
                    }
                }
            }
        } else {
            // A missing/unresolved program pauses scheduling; cached callbacks only forward.
            if (hook.active_ < hook.generations_.size()) {
                hook.Restore(hook.generations_[hook.active_]);
                hook.active_ = hook.generations_.size();
                hook.Notify("Program.Unavailable");
            }
        }
    }
    // Original tick establishes/restores GTA TLS. Preserve both arguments and result.
    return hook.original_(thread, budget);
}
} // namespace scripthookv_ce::runtime
