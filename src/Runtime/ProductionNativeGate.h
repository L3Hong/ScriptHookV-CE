#pragma once
#include <windows.h>
#include <array>
#include <atomic>
#include "NativeTranslation.h"
#include "NativeValidationEpoch.h"
namespace scripthookv_ce::runtime {
// Configured only by the validated owner WAIT bootstrap, never by an INI or
// exported enable switch. Admission follows successful loader ownership/pinning.
// This is not InvocationAllowed(): every selected call needs a fresh validator.
class ProductionNativeGate {
  public:
    using Handler = void (*)(void *);
    using Validator = bool (*)(void *, HMODULE, Handler) noexcept;
    using Stop = void (*)(void *) noexcept;
    enum class Denial {
        None,
        Unconfigured,
        Closed,
        Owner,
        Module,
        Context,
        Handler
    };
    bool Configure(translation::Profile profile, Validator validator, Stop stop, void *context) noexcept {
        if (closed_.load() ||
            (profile != translation::Profile::Legacy3889 && profile != translation::Profile::Enhanced1158_16) ||
            !validator || !stop)
            return false;
        if (owner_.load())
            return owner_.load() == GetCurrentThreadId() && validator_ == validator && stop_ == stop &&
                   context_ == context;
        validator_ = validator;
        stop_ = stop;
        context_ = context;
        owner_.store(GetCurrentThreadId(), std::memory_order_release);
        return true;
    }
    bool Admit(HMODULE module) noexcept {
        if (!module || closed_.load() || owner_.load() != GetCurrentThreadId())
            return false;
        for (std::size_t i = 0; i < moduleLimit_; ++i)
            if (modules_[i] == module)
                return true;
        for (std::size_t i = 0; i < modules_.size(); ++i)
            if (!modules_[i]) {
                modules_[i] = module;
                if (i + 1 > moduleLimit_)
                    moduleLimit_ = i + 1;
                InvalidateNativeValidation();
                return true;
            }
        return false;
    }
    void Revoke(HMODULE module) noexcept {
        if (owner_.load() != GetCurrentThreadId())
            return;
        for (std::size_t i = 0; i < moduleLimit_; ++i)
            if (modules_[i] == module) {
                modules_[i] = nullptr;
                InvalidateNativeValidation();
            }
        while (moduleLimit_ > 0 && !modules_[moduleLimit_ - 1])
            --moduleLimit_;
    }
    bool ConfiguredOrClosed() const noexcept {
        return owner_.load() != 0 || closed_.load();
    }
    bool Open() const noexcept {
        return owner_.load() != 0 && !closed_.load();
    }
    // Read-only membership query for the opt-in pool path. The caller still needs
    // the full fresh validator and executing-script/WAIT proof; no native selects.
    bool AdmitsModule(HMODULE module) const noexcept {
        if (!module || closed_.load() || owner_.load() != GetCurrentThreadId())
            return false;
        const bool admitted = AdmittedOnOwner(module);
        return admitted && !closed_.load();
    }
    Handler Select(Handler handler, HMODULE module, Denial &denial) noexcept {
        denial = Denial::None;
        if (closed_.load()) {
            denial = Denial::Closed;
            return nullptr;
        }
        if (!owner_.load()) {
            denial = Denial::Unconfigured;
            return nullptr;
        }
        if (owner_.load() != GetCurrentThreadId()) {
            denial = Denial::Owner;
            return nullptr;
        }
        const bool admitted = AdmittedOnOwner(module);
        if (!admitted) {
            denial = Denial::Module;
            return nullptr;
        }
        if (!validator_(context_, module, handler)) {
            denial = Denial::Context;
            return nullptr;
        }
        if (!handler) {
            denial = Denial::Handler;
            return nullptr;
        }
        // Close can originate on the monitoring/control thread while validating.
        if (closed_.load()) {
            denial = Denial::Closed;
            return nullptr;
        }
        return handler;
    }
    void Close() noexcept {
        if (!closed_.exchange(true))
            InvalidateNativeValidation();
    }
    void Fail() noexcept {
        const bool wasClosed = closed_.exchange(true);
        InvalidateNativeValidation();
        if (!wasClosed && owner_.load(std::memory_order_acquire) && stop_)
            stop_(context_);
    }
    static const char *Name(Denial d) noexcept {
        switch (d) {
        case Denial::None:
            return "None";
        case Denial::Unconfigured:
            return "Unconfigured";
        case Denial::Closed:
            return "Closed";
        case Denial::Owner:
            return "Owner";
        case Denial::Module:
            return "Module";
        case Denial::Context:
            return "Context";
        case Denial::Handler:
            return "UnresolvedHandler";
        }
        return "Unknown";
    }

  private:
    // Owner-thread only. Revoke changes the actual slot, so a cached admission
    // is never a cached execution permission or a scan of all ASIs per native.
    bool AdmittedOnOwner(HMODULE module) const noexcept {
        if (module && lastModule_ == module && lastSlot_ < moduleLimit_ && modules_[lastSlot_] == module)
            return true;
        for (std::size_t i=0; module && i<moduleLimit_; ++i)
            if (modules_[i] == module) { lastModule_ = module; lastSlot_ = i; return true; }
        lastModule_ = nullptr;
        return false;
    }
    mutable HMODULE lastModule_{};
    mutable std::size_t lastSlot_{};
    std::atomic<DWORD> owner_{};
    std::atomic<bool> closed_{};
    std::array<HMODULE, 128> modules_{};
    std::size_t moduleLimit_{};
    Validator validator_{};
    Stop stop_{};
    void *context_{};
};
} // namespace scripthookv_ce::runtime
