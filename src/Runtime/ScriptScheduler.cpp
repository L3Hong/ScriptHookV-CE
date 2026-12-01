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
    return g_insideScriptHookVCEScript && !InExternalCallback();
}
HMODULE ScriptScheduler::CurrentModule() const noexcept {
    return IsExecutingScript() ? g_scriptModule : nullptr;
}
bool ScriptScheduler::CurrentFunctionBelongsToModule(HMODULE module) const noexcept {
    if (!module || !IsExecutingScript() || g_scriptModule != module || !g_scriptFunction)
        return false;
    HMODULE actual{};
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(g_scriptFunction), &actual) &&
           actual == module;
}
ScriptId ScriptScheduler::Register(HMODULE mod, ScriptFunction fn) {
    // Registration may be called during ASI loading on an arbitrary thread.
    // Never convert that thread to a fiber or create the scheduler's fibers here.
    if (!fn)
        return 0;
    std::lock_guard l(m_mutex);
    if (m_shutdownRequested)
        return 0;
    auto script = std::make_shared<ScriptInstance>();
    script->id = m_nextId++;
    script->module = mod;
    script->function = fn;
    script->wakeAt = GetTickCount64();
    const auto id = script->id;
    m_scripts.emplace(id, std::move(script));
    m_registeredModules.insert(mod);
    return id;
}
ScriptId ScriptScheduler::RegisterAdditional(HMODULE mod, ScriptFunction fn) {
    if (!fn)
        return 0;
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
    script->wakeAt = GetTickCount64();
    const auto id = script->id;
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
    void *mainFiber = nullptr;
    {
        std::lock_guard l(m_mutex);
        // The ready snapshot pins this instance until SwitchToFiber returns.
        // No map walk is necessary to find our own executing fiber.
        auto *s = g_scriptInstance;
        if (s && GetCurrentThreadId() == m_ownerThread && s->fiber == GetCurrentFiber()) {
            s->wakeAt = GetTickCount64() + static_cast<ULONGLONG>(ms);
            mainFiber = m_mainFiber;
        }
    }
    if (mainFiber) {
        SwitchToFiber(mainFiber);
    }
}
bool ScriptScheduler::HasScripts() {
    std::lock_guard lock(m_mutex);
    return !m_scripts.empty();
}
void ScriptScheduler::ReportFault(HMODULE module) {
    ++m_faults;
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
    return !m_ownerThread ||
           (GetCurrentThreadId() == m_ownerThread && IsThreadAFiber() && GetCurrentFiber() == m_mainFiber);
}
bool ScriptScheduler::ReleaseOwner() {
    if (g_insideScriptHookVCEScript || g_tickActive)
        return false;
    std::lock_guard lock(m_mutex);
    if (!m_scripts.empty())
        return false;
    if (!m_ownerThread)
        return true;
    if (GetCurrentThreadId() != m_ownerThread || !IsThreadAFiber() || GetCurrentFiber() != m_mainFiber)
        return false;
    if (m_converted && !ConvertFiberToThread())
        return false;
    m_mainFiber = nullptr;
    m_ownerThread = 0;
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
    std::unique_lock ownerLock(m_mutex);
    if (!m_ownerThread) {
        m_ownerThread = GetCurrentThreadId();
        m_converted = !IsThreadAFiber();
        m_mainFiber = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
        if (!m_mainFiber) {
            m_ownerThread = 0;
            m_converted = false;
            return;
        }
    }
    if (GetCurrentThreadId() != m_ownerThread || !m_mainFiber)
        return;
    if (GetCurrentFiber() != m_mainFiber)
        return;
    ownerLock.unlock();
    std::vector<std::shared_ptr<ScriptInstance>> ready;
    std::vector<std::shared_ptr<ScriptInstance>> retired;
    {
        std::lock_guard l(m_mutex);
        const auto now = GetTickCount64();
        for (auto it = m_scripts.begin(); it != m_scripts.end();) {
            auto script = it->second;
            if (script->stopped) {
                if (!script->reaping) {
                    retired.push_back(script);
                    script->reaping = true;
                }
                ++it;
                continue;
            }
            ++it;
            if (!script->fiber) {
                script->fiber = CreateFiberEx(0, 0, FIBER_FLAG_FLOAT_SWITCH, FiberEntry, script.get());
            }
            if (script->fiber && now >= script->wakeAt)
                ready.push_back(script);
        }
    }
    for (const auto &script : retired) {
        // DeleteFiber invokes FLS callbacks, which may re-enter registration APIs.
        // Keep the map entry (and hence the module unload barrier) until done.
        if (script->fiber) {
            DeleteFiber(script->fiber);
        }
        std::lock_guard lock(m_mutex);
        script->fiber = nullptr;
        m_scripts.erase(script->id);
    }
    std::sort(ready.begin(), ready.end(), [](const auto &a, const auto &b) { return a->id < b->id; });
    for (const auto &script : ready) {
        if (script->stopped)
            continue;
        g_insideScriptHookVCEScript = true;
        g_scriptModule = script->module;
        g_scriptFunction = script->function;
        g_scriptInstance = script.get();
        {

            SwitchToFiber(script->fiber);
        }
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
    if (!m_ownerThread) {
        m_scripts.clear();
        return;
    }
    if (m_ownerThread && GetCurrentThreadId() == m_ownerThread && !g_insideScriptHookVCEScript && !g_tickActive &&
        IsThreadAFiber() && GetCurrentFiber() == m_mainFiber) {
        l.unlock();
        Tick();
    }
}
} // namespace scripthookv_ce::runtime
