#include "Runtime/Enhanced1158Runtime.h"
#include "Runtime/ProductionNativeGate.h"
#include "Runtime/ShceAbiAdapter.h"
#include "Runtime/BootstrapDiagnostics3889.h"
#include "Engine/BuildCatalog.h"
#include <map>
#include <stdexcept>

namespace {
using namespace scripthookv_ce;
namespace en = runtime::enhanced1158;
namespace p = game::enhanced1158;
void Check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
struct Memory {
    std::map<std::uintptr_t, unsigned char> bytes;
    void (*afterRead)(Memory &, std::uintptr_t, std::size_t){};
    template <class T> void Put(std::uintptr_t address, const T &value) {
        const auto *data = reinterpret_cast<const unsigned char *>(&value);
        for (std::size_t i = 0; i < sizeof(T); ++i)
            bytes[address + i] = data[i];
    }
    static bool Read(void *raw, std::uintptr_t address, void *out, std::size_t size) {
        auto &memory = *static_cast<Memory *>(raw);
        for (std::size_t i = 0; i < size; ++i) {
            const auto it = memory.bytes.find(address + i);
            if (it == memory.bytes.end())
                return false;
            static_cast<unsigned char *>(out)[i] = it->second;
        }
        if (memory.afterRead) memory.afterRead(memory, address, size);
        return true;
    }
    en::Reader Reader() {
        return {Read, this};
    }
};
struct Fixture {
    static constexpr std::uintptr_t Base = 0x140000000, PoolData = 0x240000000, Thread = 0x240001000,
                                    Other = 0x240002000, Program = 0x240003000, Collision = 0x240004000,
                                    Natives = 0x240005000, Network = 0x250000000, Wait = Base + p::Wait;
    Memory memory;
    en::Pool pool{PoolData, 2, 2};
    std::array<std::uint8_t, 0xd8> chains{};
    Fixture() {
        for (auto object : {Thread, Other, Program, Collision})
            for (unsigned i = 0; i < 0x198; ++i) memory.Put(object + i, std::uint8_t{});
        for (unsigned i = 0; i < 0xd8 + 176 * 8; ++i)
            memory.Put(Base + p::ProgramTable + i, std::uint8_t{});
        memory.Put(Base + p::ScriptPool, pool);
        memory.Put(PoolData, Other);
        memory.Put(PoolData + 8, Thread);
        memory.Put(Other + 8, std::uint32_t{7});
        memory.Put(Other + 0x10, std::uint32_t{0x1234});
        memory.Put(Thread + 8, std::uint32_t{19});
        memory.Put(Thread + 0x10, p::PersistentHash);
        chains[1 + (p::PersistentHash & 31)] = 3;
        chains[0x21 + 3] = 8;
        memory.Put(Base + p::ProgramTable, chains);
        memory.Put(Base + p::ProgramTable + 0xd8 + 3 * 8, Collision);
        memory.Put(Collision + 0x58, std::uint32_t{0x1234});
        memory.Put(Base + p::ProgramTable + 0xd8 + 8 * 8, Program);
        memory.Put(Program + 0x58, p::PersistentHash);
        memory.Put(Program + 0x40, Natives);
        memory.Put(Program + 0x2c, std::uint32_t{3});
        memory.Put(Natives, std::uintptr_t{Base + 0x1000});
        memory.Put(Natives + 8, Wait);
        memory.Put(Natives + 16, std::uintptr_t{Base + 0x2000});
        memory.Put(Base + p::Loading, std::uint32_t{});
        memory.Put(Base + p::NetworkProgress, std::uint8_t{});
        memory.Put(Base + p::NetworkObject, Network);
        memory.Put(Network + p::SessionState, std::int32_t{});
    }
};
bool Validator(void *, HMODULE, runtime::ProductionNativeGate::Handler) noexcept {
    return true;
}
void Stop(void *) noexcept {}
void Handler(void *) {}
unsigned neighborReads{};
BOOL WINAPI ChangedNeighbor(HANDLE process, LPCVOID from, LPVOID out, SIZE_T size, SIZE_T *done) {
    const auto result = ReadProcessMemory(process, from, out, size, done);
    if (result && ++neighborReads == 2 && size == 6 * sizeof(std::uintptr_t))
        static_cast<std::uintptr_t *>(out)[1] ^= 8;
    return result;
}
void CaptureDiagnostic(void *raw, const runtime::bootstrap3889::Diagnostic &detail) noexcept {
    *static_cast<runtime::bootstrap3889::Diagnostic *>(raw) = detail;
}
void SwapContracts() {
    namespace swap = runtime::bootstrap3889;
    auto *table = static_cast<void **>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(table != nullptr, "Cannot allocate test vtable");
    struct Release {
        void *address;
        ~Release() {
            VirtualFree(address, 0, MEM_RELEASE);
        }
    } release{table};
    for (unsigned i = 0; i < 6; ++i)
        table[i] = reinterpret_cast<void *>(0x10000ull + i * 16);
    const auto original = table[3], replacement = reinterpret_cast<void *>(0x20000);
    DWORD previous{};
    Check(VirtualProtect(table, 4096, PAGE_READONLY, &previous) != 0, "Cannot protect test vtable");
    for (auto layout : {swap::VtableRva, p::Vtable}) {
        const auto base = reinterpret_cast<std::uintptr_t>(table) - layout;
        swap::Diagnostic detail{};
        Check(swap::SwapTick(table + 3, original, replacement, CaptureDiagnostic, &detail, base, {}, 0, layout) &&
                  detail.neighborsChecked && detail.neighborsUnchanged && table[3] == replacement,
              "Build-specific slot swap skipped neighbor protection");
        MEMORY_BASIC_INFORMATION page{};
        Check(VirtualQuery(table, &page, sizeof page) && page.Protect == PAGE_READONLY,
              "Slot swap lost original protection");
        Check(swap::SwapTick(table + 3, replacement, original, nullptr, nullptr, base, {}, 0, layout),
              "Slot restoration failed");
        neighborReads = 0;
        swap::SlotApi api{};
        api.read = ChangedNeighbor;
        Check(!swap::SwapTick(table + 3, original, replacement, CaptureDiagnostic, &detail, base, api, 0, layout) &&
                  detail.rollbackAttempted && detail.rollbackMatched && table[3] == original,
              "Neighbor conflict did not roll back the owned slot");
        Check(VirtualQuery(table, &page, sizeof page) && page.Protect == PAGE_READONLY,
              "Rollback lost original protection");
    }
}
} // namespace

void RunEnhancedRuntimeTests() {
    SwapContracts();
    Fixture f;
    auto reader = f.memory.Reader();
    en::Thread thread{};
    Check(en::Inspect(reader, f.Base).Allowed(), "Valid Enhanced Story state rejected");
    Check(en::Persistent(reader, f.Base, thread) && thread.id == 19 && thread.address == f.Thread &&
              thread.poolSlot == f.PoolData + 8,
          "Wrong persistent thread selected");
    Check(en::Program(reader, f.Base) == f.Program, "Program collision chain lookup failed");
    en::ProgramBinding witness;
    Check(witness.Capture(reader, f.Base, f.Program) && witness.Current(reader, f.Base, f.Program),
          "WAIT program witness failed");
    // Stream an unrelated program into a different bucket during this WAIT.
    // The original fresh lookup still selects the same owner program.
    f.memory.Put(f.Base + p::ProgramTable + 0xd8 + 12 * 8, f.Other);
    Check(en::Program(reader, f.Base) == f.Program && witness.Current(reader, f.Base, f.Program),
          "Unrelated streaming program rejected an unchanged owner binding");
    f.memory.Put(f.Base + p::ProgramTable + 0xd8 + 12 * 8, std::uintptr_t{});
    Check(witness.Current(reader, f.Base, f.Program), "Unrelated unload retained a stale table witness");
    f.memory.Put(f.Collision + 0x58, p::PersistentHash);
    Check(!witness.Current(reader, f.Base, f.Program), "Earlier collision changed lookup without invalidating witness");
    f.memory.Put(f.Collision + 0x58, std::uint32_t{0x1234});
    Check(!witness.Current(reader, f.Base, f.Program), "Invalidated hash witness resurrected within WAIT");
    Check(witness.Capture(reader, f.Base, f.Program), "WAIT hash proof recapture failed");
    f.memory.Put(f.Base + p::ProgramTable + 0xd8 + 8 * 8, f.Collision);
    Check(!witness.Current(reader, f.Base, f.Program), "Program replacement retained witness");
    f.memory.Put(f.Base + p::ProgramTable + 0xd8 + 8 * 8, f.Program);
    Check(witness.Capture(reader, f.Base, f.Program), "New WAIT did not recapture replacement proof");
    f.chains[0x21 + 3] = 0;
    f.memory.Put(f.Base + p::ProgramTable, f.chains);
    Check(!witness.Current(reader, f.Base, f.Program), "Changed chain retained witness");
    f.chains[0x21 + 3] = 8;
    f.memory.Put(f.Base + p::ProgramTable, f.chains);
    Check(!witness.Current(reader, f.Base, f.Program), "Rejected witness resurrected without WAIT recapture");
    Check(witness.Capture(reader, f.Base, f.Program), "WAIT reentry did not renew program witness");
    Check(witness.Current(reader, f.Base, f.Program) && !witness.Current(reader, f.Base, f.Collision),
          "Program witness identity confusion");
    const auto slot = en::UniqueSlot(reader, f.Program, f.Wait);
    en::NativeArray originalArray{};
    Check(en::Natives(reader, f.Program, originalArray), "Missing native array");
    Check(slot == f.Natives + 8 && en::Alive(reader, f.Base, f.Thread, 19, f.Program, slot),
          "Valid WAIT binding rejected");
    Check(en::Current(reader, f.Base, thread, f.Program, slot, originalArray), "Current WAIT proof rejected");
    Check(witness.Current(reader, f.Base, f.Program) &&
              en::Current(reader, f.Base, thread, f.Program, slot, originalArray, &witness),
          "Recaptured streaming proof failed full native context validation");
    f.memory.Put(f.Base + p::ProgramTable + 0xd8 + 12 * 8, f.Other);
    Check(en::Current(reader, f.Base, thread, f.Program, slot, originalArray, &witness),
          "Streaming transition rejected teleport native context with unchanged identities");
    f.memory.afterRead = [](Memory &m, std::uintptr_t at, std::size_t) {
        if (at == Fixture::Base + p::ProgramTable) {
            m.Put(Fixture::Base + p::ProgramTable + 0xd8 + 12 * 8, std::uintptr_t{});
            m.afterRead = nullptr;
        }
    };
    Check(!witness.Current(reader, f.Base, f.Program) && !witness.Current(reader, f.Base, f.Program),
          "Unstable streaming table retained a native permission witness");
    Check(witness.Capture(reader, f.Base, f.Program), "New WAIT after stable streaming failed capture");
    auto ended = witness;
    ended = {};
    Check(!ended.Current(reader, f.Base, f.Program), "WAIT exit did not revoke program witness");
    Check(!en::Alive(reader, f.Base, f.Thread, 18, f.Program, slot), "Reused thread accepted stale id");
    Check(!en::Alive(reader, f.Base, f.Thread, 19, f.Program, slot + 1), "Misaligned WAIT slot accepted");
    Check(!en::Alive(reader, f.Base, f.Thread, 19, f.Program, f.Natives + 24), "Out of range WAIT slot accepted");
    Check(!en::Inspect({}, f.Base).Allowed() && !en::Inspect(reader, UINTPTR_MAX - 16).Allowed(),
          "Invalid reader/base accepted");

    f.memory.Put(f.Base + p::Loading, std::uint32_t{1});
    Check(en::Inspect(reader, f.Base).reason == runtime::story::Reason::Loading, "Loading permitted Enhanced scripts");
    f.memory.Put(f.Base + p::Loading, std::uint32_t{});
    f.memory.Put(f.Base + p::NetworkProgress, std::uint8_t{1});
    Check(en::Inspect(reader, f.Base).reason == runtime::story::Reason::NetworkActive,
          "Network session permitted scripts");
    f.memory.Put(f.Base + p::NetworkProgress, std::uint8_t{2});
    Check(!en::Inspect(reader, f.Base).Allowed(), "Malformed network flag accepted");
    f.memory.Put(f.Base + p::NetworkProgress, std::uint8_t{});
    f.memory.Put(f.Network + p::SessionState, std::int32_t{5});
    Check(en::Inspect(reader, f.Base).reason == runtime::story::Reason::NetworkActive,
          "Started session permitted scripts");
    f.memory.Put(f.Network + p::SessionState, std::int32_t{});
    f.memory.Put(f.Base + p::NetworkObject, std::uintptr_t{});
    Check(!en::Inspect(reader, f.Base).Allowed(), "Missing session object inferred Story Mode");
    f.memory.Put(f.Base + p::NetworkObject, f.Network);

    f.memory.Put(f.Other + 0x10, p::PersistentHash);
    Check(!en::Persistent(reader, f.Base, thread), "Duplicate persistent threads accepted");
    f.memory.Put(f.Other + 0x10, std::uint32_t{0x1234});
    auto pool = f.pool;
    pool.count = 3;
    f.memory.Put(f.Base + p::ScriptPool, pool);
    Check(!en::Current(reader, f.Base, thread, f.Program, slot, originalArray) &&
              !en::Persistent(reader, f.Base, thread),
          "Malformed/changed pool accepted");
    f.memory.Put(f.Base + p::ScriptPool, f.pool);
    f.memory.Put(f.PoolData + 8, f.Other);
    Check(!en::Current(reader, f.Base, thread, f.Program, slot, originalArray),
          "Replaced pool member retained native permission");
    f.memory.Put(f.PoolData + 8, f.Thread);
    f.memory.Put(f.Thread + 8, std::uint32_t{20});
    Check(!en::Current(reader, f.Base, thread, f.Program, slot, originalArray), "Reused thread retained permission");
    f.memory.Put(f.Thread + 8, std::uint32_t{19});

    f.chains[0x21 + 3] = 3;
    f.memory.Put(f.Base + p::ProgramTable, f.chains);
    Check(!en::Program(reader, f.Base), "Cyclic program chain accepted");
    f.chains[0x21 + 3] = 176;
    f.memory.Put(f.Base + p::ProgramTable, f.chains);
    Check(!en::Program(reader, f.Base), "Program chain out of bounds accepted");
    f.chains[0x21 + 3] = 8;
    f.memory.Put(f.Base + p::ProgramTable, f.chains);
    f.memory.Put(f.Program + 0x58, std::uint32_t{0x1234});
    Check(!en::Current(reader, f.Base, thread, f.Program, slot, originalArray),
          "Program identity change retained permission");
    f.memory.Put(f.Program + 0x58, p::PersistentHash);
    f.memory.Put(f.Natives + 16, f.Wait);
    Check(!en::UniqueSlot(reader, f.Program, f.Wait), "Ambiguous WAIT slot accepted");
    f.memory.Put(f.Natives + 16, std::uintptr_t{f.Base + 0x2000});
    f.memory.Put(f.Program + 0x40, f.Natives + 8);
    Check(!en::Current(reader, f.Base, thread, f.Program, slot, originalArray),
          "Replaced native array retained stale slot");
    f.memory.Put(f.Program + 0x40, f.Natives);
    f.memory.Put(f.Program + 0x2c, std::uint32_t{65537});
    Check(!en::UniqueSlot(reader, f.Program, f.Wait), "Unbounded native table accepted");

    const auto &profile = game::Enhanced1158Profile;
    BuildInfo build{profile.family, profile.build, profile.imageSize, profile.timestamp, profile.fingerprint, true};
    Check(game::FindBuildProfile(build) == &profile, "Enhanced profile not registered");
    build.sha256[0] ^= 1;
    Check(!game::FindBuildProfile(build), "Updated Enhanced binary inherited permission");
    runtime::ProductionNativeGate gate;
    Check(!gate.Configure(runtime::translation::Profile::Unsupported, Validator, Stop, nullptr),
          "Unsupported profile configured gate");
    Check(gate.Configure(runtime::translation::Profile::Enhanced1158_16, Validator, Stop, nullptr),
          "Enhanced gate refused owner configuration");
    auto module = reinterpret_cast<HMODULE>(0x10000);
    runtime::ProductionNativeGate::Denial denial{};
    Check(!gate.Select(Handler, module, denial) && denial == runtime::ProductionNativeGate::Denial::Module,
          "Enhanced gate admitted an unregistered module");
    Check(gate.Admit(module) && gate.Select(Handler, module, denial) == Handler, "Admitted Enhanced module rejected");
    gate.Close();
    Check(!gate.Select(Handler, module, denial), "Closed Enhanced gate allowed a native");
    runtime::shce::Record direct{};
    direct.inputHash = direct.targetHash = 1;
    direct.minArgs = direct.maxArgs = 2;
    Check(!runtime::shce::EvaluateHistoricalAbiContract(direct, 1).Permitted(),
          "Independent direct modern arity gate bypassed");
}
