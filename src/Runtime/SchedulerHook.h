#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include "NativeRuntime.h"
namespace scripthookv_ce::runtime {
// One-shot, opt-in native-import hook. Configuration and original handler remain
// alive after removal: a caller may already have fetched the old thunk pointer.
class SchedulerHook {
  public:
    enum class State : unsigned {
        Uninstalled,
        Active,
        Stopping,
        Removed,
        Conflict
    };
    using Validator = bool (*)(void *) noexcept;
    static SchedulerHook &Instance();
    bool Install(NativeHandler *writableSlot, NativeHandler expected, Validator validator,
                 void *permanentContext) noexcept;
    void RequestStop() noexcept;
    bool RemoveOnOwner() noexcept;
    State Status() const noexcept {
        return state_.load(std::memory_order_acquire);
    }
    std::uint64_t AcceptedCallbacks() const noexcept {
        return accepted_.load();
    }
    static void Callback(void *nativeContext);
    static std::uintptr_t CurrentCaller() noexcept;

  private:
    bool RestoreSlot() noexcept;
    std::atomic<State> state_{State::Uninstalled};
    std::atomic<NativeHandler> original_{};
    NativeHandler *slot_{};
    Validator validator_{};
    void *context_{};
    DWORD owner_{};
    std::atomic<std::uint64_t> accepted_{};
};
} // namespace scripthookv_ce::runtime
