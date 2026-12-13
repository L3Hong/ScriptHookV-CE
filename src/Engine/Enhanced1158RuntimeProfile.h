#pragma once
#include "Enhanced1158NativeProfile.h"
#include "GameBuildContext.h"
#include "BuildResolution.h"
#include <array>

namespace scripthookv_ce::game::enhanced1158 {
inline constexpr std::uintptr_t Tick = 0x13cfca0, Wrapper = 0x91dc20, Vtable = 0x2679270;
inline constexpr std::uintptr_t ScriptPool = 0x3ed4bd8, ProgramTable = 0x3ed0f28;
inline constexpr std::uintptr_t Globals = 0x3ed15a8, TlsIndex = 0x2e97518, ActiveScript = 0x3ed5428;
inline constexpr std::uintptr_t Loading = 0x3de22d4, NetworkProgress = 0x29cb211, NetworkObject = 0x2a7cc38;
inline constexpr std::uintptr_t SessionState = 0xb0f4, NativeReturn = 0x91e584, Wait = 0x920ea0;
inline constexpr std::uint32_t PersistentHash = 0x5700179c;
inline constexpr wchar_t InputWindowClass[] = L"sgaWindow";
inline constexpr std::array<std::uintptr_t, 3> DispatchReturns{0x920aa3, 0x920b03, 0x920b63};
inline constexpr std::array<std::uintptr_t, 6> VtableEntries{0x13f6260, 0x13cf920, Wrapper, Tick, 0x13cfe50, 0x13d0530};

// Exact instruction contracts, including the VM argument/vector layout and
// the wrapper's TLS/program/global references. These are admission checks.
inline constexpr unsigned char WrapperBytes[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57,
                                              0x53, 0x48, 0x83, 0xec, 0x28, 0x48, 0x89, 0xce};
inline constexpr unsigned char TlsBytes[]{0x4c, 0x8b, 0xa0, 0xa0, 0x07, 0x00, 0x00};
inline constexpr unsigned char TlsStoreBytes[]{0x48, 0x89, 0xb0, 0xa0, 0x07, 0x00, 0x00, 0x48, 0x89, 0x35, 0xa6,
                                               0x77, 0x5b, 0x03, 0xc6, 0x80, 0xa8, 0x07, 0x00, 0x00, 0x01};
inline constexpr unsigned char LookupBytes[]{0x0f, 0xb6, 0xc9, 0x48, 0x8b, 0x9c, 0xc8,
                                             0xd8, 0x00, 0x00, 0x00, 0x39, 0x7b, 0x58};
inline constexpr unsigned char NativeBytes[]{0x48, 0x89, 0x94, 0x24, 0x90, 0x00, 0x00, 0x00, 0x89, 0xbc, 0x24,
                                             0x98, 0x00, 0x00, 0x00, 0x48, 0x89, 0x8c, 0x24, 0xa0, 0x00, 0x00,
                                             0x00, 0xc7, 0x84, 0x24, 0xa8, 0x00, 0x00, 0x00, 0,    0,    0,
                                             0,    0x48, 0x8d, 0x8c, 0x24, 0x90, 0x00, 0x00, 0x00, 0xff, 0xd0};
struct Probe {
    std::uintptr_t rva;
    std::span<const unsigned char> bytes;
};
inline constexpr unsigned char CallBytes[]{0xff, 0x50, 0x18};
inline constexpr unsigned char LoadingBytes[]{0x83, 0x3d, 0x8d, 0x1c, 0x8b, 0x03, 0x00, 0x0f, 0x95, 0xc0, 0xc3};
inline constexpr unsigned char SessionBytes[]{0x83, 0xb8, 0xf4, 0xb0, 0x00, 0x00, 0x00, 0x0f, 0x95, 0xc0};
inline constexpr unsigned char TickBytes[]{0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89,
                                           0xce, 0x80, 0xb9, 0xce, 0x01, 0,    0,    0};
inline constexpr unsigned char NativeTableBytes[]{0x48, 0x8b, 0x44, 0x24, 0x78, 0x48, 0x8b,
                                                  0x40, 0x40, 0x48, 0x8b, 0x04, 0xc8};
inline constexpr std::array<Probe, 12> Probes{{{Wrapper, WrapperBytes},
                                               {0x91dc66, TlsBytes},
                                               {0x91dc74, TlsStoreBytes},
                                               {0x91dcb0, LookupBytes},
                                               {0x91e558, NativeBytes},
                                               {0x920aa0, CallBytes},
                                               {0x920b00, CallBytes},
                                               {0x920b60, CallBytes},
                                               {0x530640, LoadingBytes},
                                               {0x5670ff4, SessionBytes},
                                               {Tick, TickBytes},
                                               {0x91e50e, NativeTableBytes}}};

inline Report ResolveRuntime(const Image &image, const BuildInfo &build) {
    Report result;
    auto reject = [&]() {
        result.diagnostics.emplace_back("Enhanced1158.Rejected runtime instruction/layout contract");
        return result;
    };
    if (!Matches(build) || !image.base || image.bytes.size() != ImageSize || image.base > UINTPTR_MAX - ImageSize)
        return reject();
    std::array<wchar_t, std::size(InputWindowClass)> windowClass{};
    if (!image.Read(0x2946630, windowClass.data(), sizeof windowClass) ||
        std::memcmp(windowClass.data(), InputWindowClass, sizeof windowClass))
        return reject();
    for (const auto &probe : Probes) {
        std::array<unsigned char, 64> actual{};
        if (probe.bytes.size() > actual.size() ||
            !image.In(probe.rva, probe.bytes.size(), IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
            !image.Read(probe.rva, actual.data(), probe.bytes.size()) ||
            std::memcmp(actual.data(), probe.bytes.data(), probe.bytes.size()))
            return reject();
    }
    struct Reference {
        std::uintptr_t site, target;
        std::span<const unsigned char> opcode;
        unsigned length;
    };
    constexpr unsigned char movEax[]{0x8b, 0x05}, movR15[]{0x4c, 0x8b, 0x3d}, leaRax[]{0x48, 0x8d, 0x05},
        leaRdx[]{0x48, 0x8d, 0x15}, movRdx[]{0x48, 0x8b, 0x15}, movzxEax[]{0x0f, 0xb6, 0x05},
        movRax[]{0x48, 0x8b, 0x05};
    for (const auto &ref : std::array<Reference, 9>{{{0x91dc53, TlsIndex, movEax, 6},
                                                     {0x91dc6d, ActiveScript, movR15, 7},
                                                     {0x91dc9e, ProgramTable, leaRax, 7},
                                                     {0x91dcde, Globals, leaRdx, 7},
                                                     {0x920a62, ScriptPool, movRdx, 7},
                                                     {0x52ba126, NetworkProgress, movzxEax, 7},
                                                     {0x54a5832, NetworkObject, movRax, 7},
                                                     {0x5833d93, 0x2e97268, movEax, 6},
                                                     {0x58c23f3, 0x2e9726c, movEax, 6}}}) {
        const auto target = Relative(image, ref.site, ref.opcode, ref.length);
        if (!target || *target != ref.target)
            return reject();
    }
    GameBuildContext c{};
    c.base = image.base;
    c.build = Build;
    c.tick = image.base + Tick;
    c.wrapper = image.base + Wrapper;
    c.vtable = image.base + Vtable;
    c.tickSlot = c.vtable + 0x18;
    c.nativeReturn = image.base + NativeReturn;
    c.dispatchReturn = image.base + DispatchReturns[0];
    c.registrationTable = image.base + RegistrationTable;
    c.scriptPool = image.base + ScriptPool;
    c.programTable = image.base + ProgramTable;
    c.globals = image.base + Globals;
    c.tlsIndex = image.base + TlsIndex;
    c.activeScript = image.base + ActiveScript;
    c.tlsActive = 0x7a0;
    c.tlsFlag = 0x7a8;
    c.programHash = 0x58;
    c.programNatives = 0x40;
    c.programNativeCount = 0x2c;
    c.gameState = image.base + Loading;
    c.networkProgress = image.base + NetworkProgress;
    c.networkObject = image.base + NetworkObject;
    c.sessionStateOffset = SessionState;
    c.timerEntry = image.base + 0x1d5f960;
    c.timerBody = image.base + 0x5833d93;
    c.timerValue = image.base + 0x2e97268;
    c.frameCounter = image.base + 0x2e9726c;
    for (const auto &section : image.sections) {
        if ((section.flags & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ)) !=
            (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ))
            continue;
        if (c.codeRangeCount == c.codeRanges.size())
            return reject();
        c.codeRanges[c.codeRangeCount++] = {section.rva, section.size};
    }
    for (std::size_t i = 0; i < VtableEntries.size(); ++i) {
        std::uintptr_t entry{};
        if (!image.In(Vtable + i * 8, 8, IMAGE_SCN_MEM_READ, IMAGE_SCN_MEM_EXECUTE) ||
            !image.Read(Vtable + i * 8, &entry, 8) || entry != image.base + VtableEntries[i] || !c.ContainsCode(entry))
            return reject();
    }
    for (auto rva :
         {ScriptPool, ProgramTable, Globals, TlsIndex, ActiveScript, Loading, NetworkProgress, NetworkObject})
        if (!image.In(rva, 8, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE, IMAGE_SCN_MEM_EXECUTE))
            return reject();
    result.context = c;
    result.diagnostics.emplace_back("Enhanced1158.Verified script/TLS/VM/Story contracts");
    return result;
}
} // namespace scripthookv_ce::game::enhanced1158
