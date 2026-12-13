#include "Runtime/ImmutableHandlerTable.h"
#include "Runtime/ProductionNativeGate.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
void First(void *) {}
void Second(void *) {}
using Handler = void (*)(void *);
struct Record { std::uint64_t targetHash; };
bool allowed = true;
bool Context(void *, HMODULE, Handler) noexcept { return allowed; }
void Stop(void *) noexcept {}
void Check(bool condition, const char *message) { if (!condition) throw std::runtime_error(message); }
}
int main() {
    try {
        using scripthookv_ce::runtime::ImmutableHandlerTable;
        const std::array<Record,4> records{{{11},{11},{22},{0}}};
        unsigned resolutions{};
        ImmutableHandlerTable<Handler> original;
        original.Build(std::span<const Record>(records), [&](std::uint64_t hash) {
            ++resolutions; return hash == 11 ? First : nullptr;
        });
        Check(resolutions == 2, "Startup resolved duplicate historical aliases");
        for (unsigned i=0; i<10000; ++i) {
            Check(original.Find(11) == First && !original.Find(22) && !original.Find(33),
                  "Immutable handler lookup changed or unknown hash fell through");
        }
        Check(resolutions == 2, "Steady-state lookup reentered registration resolver");
        ImmutableHandlerTable<Handler> replacement;
        replacement.Build(std::span<const Record>(records), [](std::uint64_t) { return Second; });
        Check(original.Find(11) == First && replacement.Find(11) == Second,
              "Lifecycle replacement mutated a previously fetched snapshot");
        using namespace scripthookv_ce::runtime;
        ProductionNativeGate gate;
        const auto one = reinterpret_cast<HMODULE>(0x10000);
        const auto two = reinterpret_cast<HMODULE>(0x20000);
        Check(gate.Configure(translation::Profile::Enhanced1158_16, Context, Stop, nullptr) &&
              gate.Admit(one) && gate.Admit(two), "Multiple ASI admission failed");
        ProductionNativeGate::Denial denial{};
        Check(gate.Select(First, one, denial) == First && gate.Select(Second, two, denial) == Second &&
              gate.Select(First, one, denial) == First, "ASI switch corrupted cached admission");
        gate.Revoke(one);
        Check(!gate.Select(First, one, denial) && denial == ProductionNativeGate::Denial::Module,
              "Cached ASI admission survived revocation");
        allowed = false;
        Check(!gate.Select(Second, two, denial) && denial == ProductionNativeGate::Denial::Context,
              "Module cache bypassed current execution-context denial");
        std::cout << "RC5 immutable handler startup/idle/replacement regressions passed\n";
        return 0;
    } catch(const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
