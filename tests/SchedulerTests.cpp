#include "Runtime/ScriptScheduler.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <new>
#include <stdexcept>
#include <thread>

namespace {
std::atomic<std::uint64_t> g_allocs{};
std::atomic<bool> g_trackAllocs{};

void Check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

std::atomic<int> g_ticksA{}, g_ticksB{};
std::atomic<bool> g_stopScripts{};
std::atomic<bool> g_insideA{};
std::atomic<bool> g_ownershipOk{true};
std::atomic<bool> g_reentryBlocked{true};
HMODULE g_selfModule{};

void ScriptA() {
    auto &sched = scripthookv_ce::runtime::ScriptScheduler::Instance();
    while (!g_stopScripts.load(std::memory_order_acquire)) {
        g_insideA.store(true, std::memory_order_release);
        if (!sched.IsExecutingScript() || sched.CurrentModule() != g_selfModule ||
            !sched.CurrentFunctionBelongsToModule(g_selfModule))
            g_ownershipOk.store(false, std::memory_order_release);
        // Re-entrant Tick() from inside an executing script must be ignored safely.
        const int beforeB = g_ticksB.load(std::memory_order_acquire);
        sched.Tick();
        if (g_ticksB.load(std::memory_order_acquire) != beforeB)
            g_reentryBlocked.store(false, std::memory_order_release);
        g_ticksA.fetch_add(1, std::memory_order_acq_rel);
        // Yield briefly while a foreign thread concurrently hammers Tick().
        Sleep(1);
        g_insideA.store(false, std::memory_order_release);
        sched.Wait(0);
    }
}

void ScriptB() {
    auto &sched = scripthookv_ce::runtime::ScriptScheduler::Instance();
    while (!g_stopScripts.load(std::memory_order_acquire)) {
        if (!sched.IsExecutingScript() || sched.CurrentModule() != g_selfModule ||
            !sched.CurrentFunctionBelongsToModule(g_selfModule))
            g_ownershipOk.store(false, std::memory_order_release);
        g_ticksB.fetch_add(1, std::memory_order_acq_rel);
        sched.Wait(0);
    }
}
} // namespace

void *operator new(std::size_t size) {
    if (g_trackAllocs.load(std::memory_order_relaxed))
        g_allocs.fetch_add(1, std::memory_order_relaxed);
    void *p = std::malloc(size ? size : 1);
    if (!p)
        throw std::bad_alloc();
    return p;
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

int main() {
    try {
        g_selfModule = GetModuleHandleW(nullptr);
        auto &sched = scripthookv_ce::runtime::ScriptScheduler::Instance();

        Check(sched.Register(g_selfModule, ScriptA) != 0, "Register ScriptA");
        Check(sched.RegisterAdditional(g_selfModule, ScriptB) != 0, "RegisterAdditional ScriptB");
        Check(sched.RegisterAdditional(g_selfModule, ScriptB) == 0, "Duplicate RegisterAdditional must fail");

        // Warmup first two ticks so fibers & scratch capacity are established.
        sched.Tick();
        sched.Tick();
        Check(g_ticksA.load() == 2 && g_ticksB.load() == 2, "Warmup ticks failed");

        // 1. Concurrent non-owner thread calling Tick() while owner thread runs scripts:
        //    must NEVER clear or corrupt m_readyScratch / m_retiredScratch.
        std::atomic<bool> stopHammer{};
        std::atomic<std::uint64_t> foreignCalls{};
        std::thread foreign([&] {
            while (!stopHammer.load(std::memory_order_acquire)) {
                sched.Tick();
                foreignCalls.fetch_add(1, std::memory_order_relaxed);
            }
        });

        for (int i = 0; i < 20; ++i)
            sched.Tick();

        stopHammer.store(true, std::memory_order_release);
        foreign.join();

        Check(foreignCalls.load() > 0, "Foreign thread did not invoke Tick");
        Check(g_ticksA.load() == 22 && g_ticksB.load() == 22, "Script ticks dropped under concurrent foreign Tick");
        Check(g_ownershipOk.load(), "Script ownership check failed");
        Check(g_reentryBlocked.load(), "Re-entrant Tick was not blocked");

        // 2. Verify zero steady-state allocations in Tick() + Wait()
        g_allocs.store(0, std::memory_order_relaxed);
        g_trackAllocs.store(true, std::memory_order_release);
        for (int i = 0; i < 10; ++i)
            sched.Tick();
        g_trackAllocs.store(false, std::memory_order_release);
        Check(g_allocs.load() == 0, "Steady-state Tick()+Wait() performed heap allocations");
        Check(g_ticksA.load() == 32 && g_ticksB.load() == 32, "Steady-state ticks mismatch");

        // 3. Clean shutdown drain
        g_stopScripts.store(true, std::memory_order_release);
        sched.Shutdown();
        Check(!sched.HasScripts(), "Shutdown did not drain all scripts");
        Check(sched.ReleaseOwner(), "ReleaseOwner failed after drain");

        std::cout << "scheduler-regressions PASS (foreignCalls=" << foreignCalls.load() << ")\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
