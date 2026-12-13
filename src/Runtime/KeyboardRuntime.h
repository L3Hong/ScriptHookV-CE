#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <memory>
#include <vector>
#include <string>
#include <new>
#include "ScriptScheduler.h"
#include "NativeFaultBoundary.h"
#include "../Engine/MemoryValidation.h"
#include "../Diagnostics/Logger.h"
#pragma comment(lib, "user32.lib")
namespace scripthookv_ce::runtime {
using KeyboardHandler = void (*)(DWORD, WORD, BYTE, BOOL, BOOL, BOOL, BOOL);
struct KeyboardEvent {
    DWORD key{};
    WORD repeats{};
    BYTE scan{};
    BOOL extended{}, alt{}, wasDown{}, up{};
    static bool Decode(UINT message, WPARAM key, LPARAM bits, KeyboardEvent &out) noexcept {
        // Original WndProc RVA 0x7460 accepts exactly 100/101/104/105.
        if (message != WM_KEYDOWN && message != WM_KEYUP && message != WM_SYSKEYDOWN && message != WM_SYSKEYUP)
            return false;
        const auto value = static_cast<std::uintptr_t>(bits);
        out = {static_cast<DWORD>(key), static_cast<WORD>(value), static_cast<BYTE>(value >> 16),
               BOOL((value >> 24) & 1), BOOL((value >> 29) & 1),  BOOL((value >> 30) & 1),
               BOOL((value >> 31) & 1)};
        return true;
    }
};
class KeyboardRuntime {
    struct Entry {
        KeyboardHandler function{};
        HMODULE module{};
        std::atomic<bool> active{true};
    };
    struct Invocation {
        KeyboardHandler function;
        KeyboardEvent event;
    };
    std::mutex mutex_, bindingMutex_;
    std::vector<std::shared_ptr<Entry>> entries_;
    std::atomic<std::size_t> activeCount_{};
    std::atomic<bool> closed_{};
    std::atomic<HWND> window_{};
    std::atomic<WNDPROC> original_{};
    DWORD owner_{};
    std::atomic<unsigned long long> dispatched_{};
    static void Invoke(void *raw) {
        const auto &call = *static_cast<Invocation *>(raw);
        const auto &e = call.event;
        call.function(e.key, e.repeats, e.scan, e.extended, e.alt, e.wasDown, e.up);
    }
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM key, LPARAM bits) {
        auto &runtime = Instance();
        const auto original = runtime.original_.load();
        KeyboardEvent event{};
        if (!runtime.closed_.load() && KeyboardEvent::Decode(message, key, bits, event))
            runtime.Dispatch(event);
        return original ? CallWindowProcA(original, window, message, key, bits)
                        : DefWindowProcA(window, message, key, bits);
    }

  public:
    static KeyboardRuntime &Instance() {
        // Registered callbacks/modules are process-lifetime pinned. Their final
        // unregister can run after CRT atexit; retain registry state until OS teardown.
        alignas(KeyboardRuntime) static unsigned char storage[sizeof(KeyboardRuntime)];
        static auto *const runtime = ::new (storage) KeyboardRuntime;
        return *runtime;
    }
    bool Register(KeyboardHandler function) {
        if (!function || closed_.load())
            return false;
        HMODULE module{};
        // A fetched callback can outlive unregister. Permanently retain its code.
        if (!memory::PinModuleAtAddress(reinterpret_cast<const void *>(function), &module))
            return false;
        std::lock_guard lock(mutex_);
        if (closed_.load())
            return false;
        for (const auto &entry : entries_)
            if (entry->active && entry->function == function)
                return false;
        auto entry = std::make_shared<Entry>();
        entry->function = function;
        entry->module = module;
        entries_.push_back(entry);
        activeCount_.fetch_add(1, std::memory_order_release);
        return true;
    }
    bool Unregister(KeyboardHandler function) {
        std::lock_guard lock(mutex_);
        for (const auto &entry : entries_)
            if (entry->function == function && (entry->active || closed_.load())) {
                if (entry->active.exchange(false, std::memory_order_acq_rel))
                    activeCount_.fetch_sub(1, std::memory_order_release);
                return true;
            }
        return false;
    }
    bool HasCallbacks() {
        return activeCount_.load(std::memory_order_acquire) != 0;
    }
    void RevokeModule(HMODULE module) {
        if (!module)
            return;
        std::lock_guard lock(mutex_);
        for (const auto &entry : entries_)
            if (entry->module == module && entry->active.exchange(false, std::memory_order_acq_rel))
                activeCount_.fetch_sub(1, std::memory_order_release);
        // An invocation already fetched outside this lock may finish. Its module is
        // permanently pinned; retirement is never permission to unmap callback code.
    }
    bool HasModuleCallbacks(HMODULE module) {
        std::lock_guard lock(mutex_);
        for (const auto &e : entries_)
            if (e->active && e->module == module)
                return true;
        return false;
    }
    bool ModulePinned(HMODULE module) {
        std::lock_guard lock(mutex_);
        for (const auto &e : entries_)
            if (e->module == module)
                return true;
        return false;
    }
    void Dispatch(const KeyboardEvent &event) {
        if (closed_.load(std::memory_order_acquire) || activeCount_.load(std::memory_order_acquire) == 0)
            return;
        thread_local unsigned dispatchDepth{};
        thread_local std::vector<std::shared_ptr<Entry>> tlsScratch;
        struct DepthGuard {
            unsigned &d;
            explicit DepthGuard(unsigned &v) : d(v) { ++d; }
            ~DepthGuard() { --d; }
        } depthGuard(dispatchDepth);
        std::vector<std::shared_ptr<Entry>> reentrantSnapshot;
        auto &snapshot = (dispatchDepth == 1) ? tlsScratch : reentrantSnapshot;
        snapshot.clear();
        struct SnapshotGuard {
            std::vector<std::shared_ptr<Entry>> &buf;
            ~SnapshotGuard() { buf.clear(); }
        } snapshotGuard{snapshot};
        {
            std::lock_guard lock(mutex_);
            for (const auto &entry : entries_)
                if (entry->active.load(std::memory_order_acquire))
                    snapshot.push_back(entry);
        }
        ScriptScheduler::ExternalCallbackScope scope;
        unsigned delivered{};
        for (const auto &entry : snapshot) {
            if (closed_.load(std::memory_order_acquire) || !entry->active.load(std::memory_order_acquire))
                continue;
            Invocation call{entry->function, event};
            unsigned fault{};
            try {
                fault = InvokeNativeContained(Invoke, &call);
            } catch (...) {
                fault = 0xe06d7363;
            } // Nonstandard C++ callback fault is diagnosed, never forwarded through User32.
            if (fault) {
                if (entry->active.exchange(false, std::memory_order_acq_rel))
                    activeCount_.fetch_sub(1, std::memory_order_release);
                ScriptScheduler::Instance().ReportFault(entry->module);
                log::Write(log::Level::Error,
                           "Keyboard.CallbackFault callbackDisabled=1 moduleRetained=1 code=" + std::to_string(fault));
            } else {
                ++dispatched_;
                ++delivered;
            }
        }
#if defined(SCRIPTHOOKV_CE_RESEARCH_INSTRUMENTATION)
        if (event.key == VK_F4)
            log::Write(log::Level::Info,
                       "Keyboard.F4 up=" + std::to_string(event.up) + " repeats=" + std::to_string(event.repeats) +
                           " delivered=" + std::to_string(delivered) + " tid=" + std::to_string(GetCurrentThreadId()));
#else
        (void)delivered;
#endif
    }
    bool Bind(HWND window) {
        std::lock_guard bindingLock(bindingMutex_);
        DWORD pid{};
        const auto thread = GetWindowThreadProcessId(window, &pid);
        if (closed_.load() || !window || !thread || pid != GetCurrentProcessId() || window_.load()) {
            log::Write(log::Level::Error, "Keyboard.BindRejected invalidWindowOrProcessOrState=1 caller=" +
                                              std::to_string(GetCurrentThreadId()) + " windowThread=" +
                                              std::to_string(thread) + " pid=" + std::to_string(pid));
            return false;
        }
        const auto original = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(window, GWLP_WNDPROC));
        if (!original)
            return false;
        // Blade installs from its initializer worker. Window ownership is not script
        // execution ownership: callbacks stay in User32 and cannot invoke script natives.
        original_.store(original);
        owner_ = thread;
        SetLastError(0);
        const auto previous = SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WindowProc));
        if (!previous) {
            log::Write(log::Level::Error,
                       "Keyboard.BindRejected SetWindowLongPtrError=" + std::to_string(GetLastError()));
            owner_ = 0;
            return false;
        }
        original_ = reinterpret_cast<WNDPROC>(previous);
        window_ = window;
        log::Write(log::Level::Info, "Keyboard.WindowBound owner=" + std::to_string(owner_) +
                                         " installer=" + std::to_string(GetCurrentThreadId()));
        return true;
    }
    bool Close() {
        std::lock_guard bindingLock(bindingMutex_);
        closed_ = true;
        {
            std::lock_guard lock(mutex_);
            for (const auto &e : entries_)
                if (e->active.exchange(false, std::memory_order_acq_rel))
                    activeCount_.fetch_sub(1, std::memory_order_release);
        }
        const auto window = window_.load();
        if (!window)
            return true;
        if (!IsWindow(window)) {
            window_ = nullptr;
            return true;
        }
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrA(window, GWLP_WNDPROC)) != WindowProc)
            return false;
        const auto old = SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original_.load()));
        if (old != reinterpret_cast<LONG_PTR>(WindowProc))
            return false;
        window_ = nullptr;
        log::Write(log::Level::Info,
                   "Keyboard.Restored callbacks=" + std::to_string(dispatched_.load()) + " modulesPinned=1");
        return true;
    }
};
} // namespace scripthookv_ce::runtime
