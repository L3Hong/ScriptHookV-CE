#pragma once
#include "NativeRuntime.h"
#include "BootstrapDiagnostics3889.h"
#include <array>
#include <atomic>
#include <windows.h>
namespace scripthookv_ce::runtime {
// Immutable generations keep already-fetched WAIT callbacks safe across reloads.
// Install/configuration are one-shot; caller must pin this module until exit.
class DispatchBootstrap {
  public:
    using Tick = std::uint32_t(__fastcall *)(void *, std::uint32_t);
    struct Binding {
        NativeHandler *slot{};
        NativeHandler original{};
        std::uintptr_t program{};
        void *thread{};
        std::uint32_t id{};
    };
    struct Operations {
        bool (*entry)(void *, void *, std::uintptr_t) noexcept;
        // false = selected program unavailable; true/empty = unrelated script.
        bool (*find)(void *, void *, Binding &) noexcept;
        bool (*validateContext)(void *, const Binding &, std::uintptr_t) noexcept;
        bool (*alive)(void *, const Binding &) noexcept;
        void (*event)(void *, const char *) noexcept;
        void *context{};
        bootstrap3889::Sink diagnostic{};
        std::uintptr_t imageBase{};
        // Only used inside the dynamic extent of a fully validated WAIT turn.
        // Null preserves the original full validator for other integrations.
        bool (*validateNative)(void *, const Binding &, std::uintptr_t) noexcept {};
        const char *(*nativeFailure)(void *) noexcept {};
        bool (*frame)(void *, std::uint32_t &) noexcept {};
        // Observer only: called after a new validated binding is installed.
        // Never called by ordinary WAIT execution or an unsuccessful install.
        void (*installed)(void *, const Binding &) noexcept {};
        std::uintptr_t vtableRva{bootstrap3889::VtableRva};
        bool (*current)(void *, const Binding &, std::uintptr_t) noexcept {};
    };
    enum class State {
        Empty,
        Armed,
        Active,
        Stopping,
        Removed,
        Conflict
    };
    static DispatchBootstrap &Instance();
    bool Arm(Tick *slot, Tick expected, Operations operations) noexcept;
    void Stop(bool drainCurrentTurn = false) noexcept;
    bool ValidateWaitCallback() noexcept;
    bool ValidateExecutingScript() noexcept;
    const char *NativeFailure() const noexcept;
    std::uint64_t NativeTurnId() const noexcept;
    State Status() const noexcept {
        return state_.load(std::memory_order_acquire);
    }
    static std::uint32_t __fastcall Callback(void *, std::uint32_t);

  private:
    struct Generation {
        Binding binding{};
        NativeHandler thunk{};
        bool first{}, validated{};
    };
    template <std::size_t Index> static void Wait(void *);
    void OnWait(std::size_t, void *, std::uintptr_t);
    bool Restore(Generation &) noexcept;
    void Notify(const char *text) noexcept;
    std::atomic<State> state_{State::Empty};
    Tick *slot_{};
    Tick original_{};
    Operations operations_{};
    DWORD tickOriginalProtection_{};
    std::atomic<DWORD> owner_{};
    // 0 running, 1 deadline drain, 2 immediate stop. Immediate always wins.
    std::atomic<unsigned> stopMode_{};
    std::array<Generation, 16> generations_{};
    std::size_t used_{}, active_{16};
};
} // namespace scripthookv_ce::runtime
