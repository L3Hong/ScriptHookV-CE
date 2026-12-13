#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <atomic>
#include <unordered_set>
#include <vector>
namespace scripthookv_ce::runtime {
using ScriptId = std::uint64_t;
using ScriptFunction = void (*)();
struct ScriptInstance {
    ScriptId id{};
    HMODULE module{};
    ScriptFunction function{};
    void *fiber{};
    ULONGLONG wakeAt{};
    std::atomic<bool> stopped{};
    bool reaping{};
    bool functionVerified{};
};
class ScriptScheduler {
  public:
    struct ExternalCallbackScope {
        ExternalCallbackScope() noexcept;
        ~ExternalCallbackScope();
    };
    static bool InExternalCallback() noexcept;
    static ScriptScheduler &Instance();
    void *MainFiber() const noexcept {
        return m_mainFiber.load(std::memory_order_acquire);
    }
    bool IsExecutingScript() const noexcept;
    HMODULE CurrentModule() const noexcept;
    bool CurrentFunctionBelongsToModule(HMODULE) const noexcept;
    ScriptId Register(HMODULE, ScriptFunction);
    ScriptId RegisterAdditional(HMODULE, ScriptFunction);
    void UnregisterModule(HMODULE);
    void UnregisterFunction(ScriptFunction);
    bool HasModuleScripts(HMODULE);
    bool HasScripts();
    void RejectUnmappedRegistrations();
    void ReportFault(HMODULE);
    bool HasFaults() const noexcept {
        return m_faults.load() != 0;
    }
    bool CanTickOnCurrentThread();
    bool ReleaseOwner();
    void Wait(DWORD);
    void Tick();
    void Shutdown();

  private:
    ScriptScheduler() = default;
    ~ScriptScheduler() = default;
    ScriptScheduler(const ScriptScheduler &) = delete;
    ScriptScheduler &operator=(const ScriptScheduler &) = delete;
    std::mutex m_mutex;
    std::unordered_map<ScriptId, std::shared_ptr<ScriptInstance>> m_scripts;
    std::unordered_set<HMODULE> m_registeredModules;
    std::vector<std::shared_ptr<ScriptInstance>> m_orderedScripts;
    std::vector<std::shared_ptr<ScriptInstance>> m_readyScratch;
    std::vector<std::shared_ptr<ScriptInstance>> m_retiredScratch;
    std::atomic<bool> m_faults{};
    std::atomic<void *> m_mainFiber{};
    std::atomic<DWORD> m_ownerThread{};
    ScriptId m_nextId{1};
    bool m_converted{}, m_shutdownRequested{};
};
} // namespace scripthookv_ce::runtime
