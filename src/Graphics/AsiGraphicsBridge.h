#pragma once
#include "GraphicsRuntime.h"
#include <new>
#include "../Runtime/ScriptScheduler.h"
#include "../Runtime/NativeFaultBoundary.h"
namespace scripthookv_ce::graphics {
// Loader integration seam. Admit only AFTER LoadLibrary succeeds; FailedLoad
// and draining revocation must run outside DllMain. No production host wires
// this seam until the GTA presentation provider is verified.
class AsiGraphicsBridge final {
    struct Module {
        HMODULE address{};
        std::atomic<bool> active{true};
        Module *next{};
    };
    std::atomic<Module *> m_modules{};
    static bool Active(void *raw, HMODULE module) noexcept {
        auto &self = *static_cast<AsiGraphicsBridge *>(raw);
        for (auto *entry = self.m_modules.load(std::memory_order_acquire); entry; entry = entry->next)
            if (entry->address == module)
                return entry->active.load();
        return false;
    }
    static bool Invoke(void *, PresentCallback function, void *chain) noexcept {
        runtime::ScriptScheduler::ExternalCallbackScope scope;
        struct Call {
            PresentCallback function;
            void *chain;
        } call{function, chain};
        try {
            return runtime::InvokeNativeContained(
                       [](void *raw) {
                           auto &c = *static_cast<Call *>(raw);
                           c.function(c.chain);
                       },
                       &call) == 0;
        } catch (...) {
            return false;
        }
    }
    static void Fault(void *raw, HMODULE module) noexcept {
        auto &self = *static_cast<AsiGraphicsBridge *>(raw);
        self.BeginRevoke(module);
        try {
            runtime::ScriptScheduler::Instance().ReportFault(module);
        } catch (...) {
            self.backend.RequestStop();
        }
    }

  public:
    Runtime backend;
    explicit AsiGraphicsBridge(Admission admission) : backend(admission, {Active, Invoke, Fault, this}) {}
    ~AsiGraphicsBridge() {
        auto *entry = m_modules.load();
        while (entry) {
            auto *next = entry->next;
            delete entry;
            entry = next;
        }
    }
    bool Admit(HMODULE module) {
        if (!module)
            return false;
        HMODULE pinned{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                reinterpret_cast<LPCWSTR>(module), &pinned) ||
            pinned != module)
            return false;
        for (auto *entry = m_modules.load(std::memory_order_acquire); entry; entry = entry->next)
            if (entry->address == module)
                return entry->active.load();
        auto *entry = new (std::nothrow) Module;
        if (!entry) {
            backend.RequestStop();
            return false;
        }
        entry->address = module;
        auto *head = m_modules.load(std::memory_order_acquire);
        do {
            for (auto *current = head; current; current = current->next)
                if (current->address == module) {
                    const bool active = current->active.load();
                    delete entry;
                    return active;
                }
            entry->next = head;
        } while (!m_modules.compare_exchange_weak(head, entry, std::memory_order_acq_rel, std::memory_order_acquire));
        return true;
    }
    void BeginRevoke(HMODULE module) noexcept {
        for (auto *entry = m_modules.load(std::memory_order_acquire); entry; entry = entry->next)
            if (entry->address == module)
                entry->active = false;
    }
    void DrainRevoke(HMODULE module) {
        BeginRevoke(module);
        backend.RevokeModule(module);
    }
    void FailedLoad() {
        backend.RejectInactiveModules();
    }
};
} // namespace scripthookv_ce::graphics
