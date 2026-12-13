#include "ScriptScheduler.h"
#include <vector>
#include <algorithm>
#include "NativeFaultBoundary.h"
#include <cstdlib>
#include <string>
#include <new>
#include "../Diagnostics/Logger.h"
namespace scripthookv_ce::runtime {
namespace {
void RunScript(void *raw) {
    static_cast<ScriptInstance *>(raw)->function();
}
void CALLBACK FiberEntry(void *raw) {
    auto *script = static_cast<ScriptInstance *>(raw);
    unsigned fault{};
    try {
        fault = InvokeNativeContained(RunScript, script);
    } catch (...) {
        fault = 0xe06d7363;
    } // Nonstandard C++ exceptions are diagnosed below, never hidden as success.
    script->stopped = true;
    if (fault) {
        ScriptScheduler::Instance().ReportFault(script->module);
        log::Write(log::Level::Error, "ASI.ScriptFault id=" + std::to_string(script->id) +
                                          " exception=" + std::to_string(fault) + " moduleScriptsCancelled=1");
    }
    SwitchToFiber(ScriptScheduler::Instance().MainFiber());
    std::abort(); // A completed/cancelled fiber must never be resumed.
}
} // namespace
ScriptScheduler &ScriptScheduler::Instance() {
    // Pinned ASIs can unregister during DLL_PROCESS_DETACH after CRT atexit.
    // Owner Shutdown drains fibers; process teardown must not destroy the map
    // before those final callbacks. Static storage needs no heap allocation.
    alignas(ScriptScheduler) static unsigned char storage[sizeof(ScriptScheduler)];
    static auto *const s = ::new (storage) ScriptScheduler;
    return *s;
}
namespace {
thread_local bool g_insideScriptHookVCEScript = false;
thread_local bool g_tickActive = false;
thread_local HMODULE g_scriptModule{};
} // namespace
namespace {
thread_local unsigned g_externalCallbackDepth{};
}
namespace {
thread_local ScriptFunction g_scriptFunction{};
}
namespace {
thread_local ScriptInstance *g_scriptInstance{};
thread_local bool g_scriptFunctionVerified = false;
}
ScriptScheduler::ExternalCallbackScope::ExternalCallbackScope() noexcept {
    ++g_externalCallbackDepth;
}
ScriptScheduler::ExternalCallbackScope::~ExternalCallbackScope() {
    --g_externalCallbackDepth;
}
bool ScriptScheduler::InExternalCallback() noexcept {
    return g_externalCallbackDepth != 0;
}
bool ScriptScheduler::IsExecutingScript() const noexcept {
    return g_insideScriptHookVCEScript && !InExternalCallback() && g_scriptInstance &&
           GetCurrentFiber() == g_scriptInstance->fiber;
}
HMODULE ScriptScheduler::CurrentModule() const noexcept {
    return IsExecutingScript() ? g_scriptModule : nullptr;
}
bool ScriptScheduler::CurrentFunctionBelongsToModule(HMODULE module) const noexcept {
    if (!module || !IsExecutingScript() || g_scriptModule != module || !g_scriptFunction)
        return false;
    return g_scriptFunctionVerified;
}
ScriptId ScriptScheduler::Register(HMODULE mod, ScriptFunction fn) {
    // Registration may be called during ASI loading on an arbitrary thread.
    // Never convert that thread to a fiber or create the scheduler's fibers here.
    if (!fn)
        return 0;
    HMODULE actual{};
    const bool verified = mod && GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(fn), &actual) && actual == mod;
    if (mod && !verified) return 0;
    std::lock_guard l(m_mutex);
    if (m_shutdownRequested)
        return 0;
    auto script = std::make_shared<ScriptInstance>();
    script->id = m_nextId++;
    script->module = mod;
    script->function = fn;
    // Verification was performed before taking the registry lock.
    script->functionVerified = verified;
    script->wakeAt = GetTickCount64();
    const auto id = script->id;
    m_orderedScripts.push_back(script);
    m_scripts.emplace(id, std::move(script));
    m_registeredModules.insert(mod);
    return id;
}
ScriptId ScriptScheduler::RegisterAdditional(HMODULE mod, ScriptFunction fn) {
    if (!fn)
        return 0;
    HMODULE actual{};
    const bool verified = mod && GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(fn), &actual) && actual == mod;
    if (mod && !verified) return 0;
    std::lock_guard lock(m_mutex);
    if (m_shutdownRequested || !m_registeredModules.contains(mod))
        return 0;
    for (const auto &[id, s] : m_scripts)
        if (s->module == mod && s->function == fn)
            return 0;
    auto script = std::make_shared<ScriptInstance>();
    script->id = m_nextId++;
    script->module = mod;
    script->function = fn;
    // Verification was performed before taking the registry lock.
    script->functionVerified = verified;
    script->wakeAt = GetTickCount64();
    const auto id = script->id;
    m_orderedScripts.push_back(script);
    m_scripts.emplace(id, std::move(script));
    return id;
}
void ScriptScheduler::UnregisterModule(HMODULE mod) {
    std::lock_guard l(m_mutex);
    for (auto &[id, s] : m_scripts)
        if (s->module == mod)
            s->stopped = true;
    m_registeredModules.erase(mod);
    // Fiber deletion and erasure are deferred to the owner thread's Tick().
}
void ScriptScheduler::UnregisterFunction(ScriptFunction fn) {
    std::lock_guard l(m_mutex);
    for (auto &[id, s] : m_scripts)
        if (s->function == fn)
            s->stopped = true;
}
bool ScriptScheduler::HasModuleScripts(HMODULE mod) {
    std::lock_guard lock(m_mutex);
    for (const auto &[id, script] : m_scripts)
        if (script->module == mod)
            return true;
    return false;
}
void ScriptScheduler::Wait(DWORD ms) {
    if (!IsExecutingScript())
        return;
    // Wait runs strictly on the single owner thread while Tick() is suspended
    // inside SwitchToFiber; s->wakeAt is only read on this same owner thread.
    auto *s = g_scriptInstance;
    void *mainFiber = m_mainFiber.load(std::memory_order_acquire);
    if (s && mainFiber && GetCurrentThreadId() == m_ownerThread.load(std::memory_order_acquire) &&
        s->fiber == GetCurrentFiber()) {
        s->wakeAt = GetTickCount64() + static_cast<ULONGLONG>(ms);
        SwitchToFiber(mainFiber);
    }
}
bool ScriptScheduler::HasScripts() {
    std::lock_guard lock(m_mutex);
    return !m_scripts.empty();
}
void ScriptScheduler::ReportFault(HMODULE module) {
    m_faults.store(true, std::memory_order_release);
    std::lock_guard lock(m_mutex);
    for (const auto &[id, s] : m_scripts)
        if (module ? s->module == module : (IsThreadAFiber() && s->fiber == GetCurrentFiber()))
            s->stopped = true;
}
void ScriptScheduler::RejectUnmappedRegistrations() {
    // LoadLibrary may call scriptRegister and then fail DllMain. Never execute
    // that now-unmapped callback. Query loader state outside the scheduler lock:
    // another DllMain may hold the loader lock while calling scriptRegister.
    std::vector<std::shared_ptr<ScriptInstance>> snapshot;
    {
        std::lock_guard lock(m_mutex);
        for (const auto &[id, s] : m_scripts)
            if (!s->fiber)
                snapshot.push_back(s);
    }
    for (const auto &s : snapshot) {
        HMODULE actual{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(s->function), &actual) &&
            (!s->module || actual == s->module))
            continue;
        std::lock_guard lock(m_mutex);
        if (!s->fiber) {
            s->stopped = true;
            m_registeredModules.erase(s->module);
        }
    }
}
bool ScriptScheduler::CanTickOnCurrentThread() {
    if (g_insideScriptHookVCEScript || g_tickActive)
        return false;
    std::lock_guard lock(m_mutex);
    const auto owner = m_ownerThread.load(std::memory_order_acquire);
    return !owner || (GetCurrentThreadId() == owner && IsThreadAFiber() &&
                      GetCurrentFiber() == m_mainFiber.load(std::memory_order_acquire));
}
bool ScriptScheduler::ReleaseOwner() {
    if (g_insideScriptHookVCEScript || g_tickActive)
        return false;
    std::lock_guard lock(m_mutex);
    if (!m_scripts.empty())
        return false;
    const auto owner = m_ownerThread.load(std::memory_order_acquire);
    if (!owner)
        return true;
    if (GetCurrentThreadId() != owner || !IsThreadAFiber() ||
        GetCurrentFiber() != m_mainFiber.load(std::memory_order_acquire))
        return false;
    if (m_converted && !ConvertFiberToThread())
        return false;
    m_mainFiber.store(nullptr, std::memory_order_release);
    m_ownerThread.store(0, std::memory_order_release);
    m_converted = false;
    return true;
}
void ScriptScheduler::Tick() {

    // IMPORTANT: Tick must be called from a verified GTA script-thread callback.
    // Production entry is the opt-in WAIT hook; never invoke this from a loader worker.
    if (g_insideScriptHookVCEScript || g_tickActive) {
        return;
    } // Includes FLS destruction callbacks.
    struct TickScope {
        TickScope() {
            g_tickActive = true;
        }
        ~TickScope() {
            g_tickActive = false;
        }
    } scope;
    struct ScratchGuard {
        std::vector<std::shared_ptr<ScriptInstance>> *ready{};
        std::vector<std::shared_ptr<ScriptInstance>> *retired{};
        ~ScratchGuard() {
            if (ready)
                ready->clear();
            if (retired)
                retired->clear();
        }
    } scratchGuard;
    {
        std::lock_guard l(m_mutex);
        auto owner = m_ownerThread.load(std::memory_order_relaxed);
        if (!owner) {
            owner = GetCurrentThreadId();
            m_converted = !IsThreadAFiber();
            void *mainFiber = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
            if (!mainFiber) {
                m_converted = false;
                return;
            }
            m_mainFiber.store(mainFiber, std::memory_order_release);
            m_ownerThread.store(owner, std::memory_order_release);
        }
        void *mainFiber = m_mainFiber.load(std::memory_order_relaxed);
        if (GetCurrentThreadId() != owner || !mainFiber || GetCurrentFiber() != mainFiber)
            return;
        // Scratch buffers are owned exclusively by the verified owner thread on its
        // main fiber and are touched only after ownership and re-entry checks pass.
        m_readyScratch.clear();
        m_retiredScratch.clear();
        scratchGuard.ready = &m_readyScratch;
        scratchGuard.retired = &m_retiredScratch;
        const auto now = GetTickCount64();
        for (const auto &script : m_orderedScripts) {
            if (script->stopped.load(std::memory_order_acquire)) {
                if (!script->reaping) {
                    m_retiredScratch.push_back(script);
                    script->reaping = true;
                }
                continue;
            }
            if (!script->fiber) {
                script->fiber = CreateFiberEx(0, 0, FIBER_FLAG_FLOAT_SWITCH, FiberEntry, script.get());
            }
            if (script->fiber && now >= script->wakeAt)
                m_readyScratch.push_back(script);
        }
    }
    for (const auto &script : m_retiredScratch) {
        // DeleteFiber invokes FLS callbacks, which may re-enter registration APIs.
        // Keep the map entry (and hence the module unload barrier) until done.
        if (script->fiber) {
            DeleteFiber(script->fiber);
        }
        std::lock_guard lock(m_mutex);
        script->fiber = nullptr;
        m_scripts.erase(script->id);
        std::erase(m_orderedScripts, script);
    }
    for (const auto &script : m_readyScratch) {
        if (script->stopped.load(std::memory_order_acquire))
            continue;
        g_insideScriptHookVCEScript = true;
        g_scriptModule = script->module;
        g_scriptFunction = script->function;
        g_scriptInstance = script.get();
        g_scriptFunctionVerified = script->functionVerified;
        {
            SwitchToFiber(script->fiber);
        }
        g_scriptFunctionVerified = false;
        g_scriptInstance = nullptr;
        g_scriptFunction = nullptr;
        g_scriptModule = nullptr;
        g_insideScriptHookVCEScript = false;
    }
}
void ScriptScheduler::Shutdown() {
    std::unique_lock l(m_mutex);
    m_shutdownRequested = true;
    m_registeredModules.clear();
    for (auto &[id, s] : m_scripts)
        s->stopped = true;
    // Never free a fiber or its backing ScriptInstance from a foreign thread.
    // Owner-thread Tick performs cleanup; runtime shutdown must coordinate
    // a final owner-thread drain before unloading plugin DLLs.
    const auto owner = m_ownerThread.load(std::memory_order_acquire);
    if (!owner) {
        m_scripts.clear();
        m_orderedScripts.clear();
        return;
    }
    if (owner && GetCurrentThreadId() == owner && !g_insideScriptHookVCEScript && !g_tickActive &&
        IsThreadAFiber() && GetCurrentFiber() == m_mainFiber.load(std::memory_order_acquire)) {
        l.unlock();
        Tick();
    }
}
} // namespace scripthookv_ce::runtime
