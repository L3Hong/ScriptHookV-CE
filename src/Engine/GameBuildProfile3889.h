#pragma once
#include <cstdint>
#include <array>
#include "GameBuildProfile3889Pools.h"
// Executable/layout metadata, deliberately separate from native hash translation.
namespace scripthookv_ce::game::legacy3889 {
inline constexpr std::uintptr_t ImageSize = 0x3e5bc00, DumpImageSize = 0x3e5c000;
inline constexpr unsigned Build = 3889, Timestamp = 1783602899;
// GET_FRAME_COUNT: original SDK FC8202EFC642E6F2 -> 8034325BF6D6E41F.
// Independent exact-DLL translation and identical bodies in both 3889 dumps;
// The frame counter is optional telemetry and never grants invocation permission.
inline constexpr std::uintptr_t FrameCountEntry = 0xd2a56c, FrameCountBody = 0x3bfff85, FrameCounter = 0x2e9e564;
inline constexpr unsigned char Evidence_frameCount[]{0x48, 0x8b, 0x11, 0x8b, 0x05, 0xd6, 0xe5, 0x29, 0xff, 0x89, 0x02};
// Exact original DLL versionString table 0x56f70 row 102: VER_1_0_3889_0.
inline constexpr int ScriptHookVersion = 102;
inline constexpr std::array<std::uint16_t, 4> FileVersion{1, 0, static_cast<std::uint16_t>(Build), 0};
// Original DLL table 0x59418 row 102; both dumps load this HWND into GetClientRect.
inline constexpr std::uintptr_t InputWindowSlot = 0x2a7efe0, InputWindowProbe = 0x13d4fc3,
                                InputClientRectImport = 0x1937d9c;
inline constexpr unsigned char Evidence_inputWindow[]{0x48, 0x8b, 0x0d, 0x16, 0xa0, 0x6a, 0x01, 0x48, 0x8d,
                                                      0x55, 0xa0, 0xff, 0x15, 0xc8, 0x2d, 0x56, 0x00};
// Required data targets use the observed live image mapping:
// all seven required data targets are MEM_IMAGE/PAGE_EXECUTE_READWRITE in
// GTA's own allocation despite non-executable PE data sections.
inline constexpr unsigned LiveDataProtection = 0x40;
inline constexpr std::array<std::uint8_t, 32> Fingerprint{
    0x67, 0x7e, 0x4e, 0x35, 0x5c, 0xfb, 0xdb, 0x13, 0x27, 0x3b, 0x1d, 0x99, 0x24, 0x07, 0xe3, 0xc2,
    0x61, 0xb3, 0xa1, 0x08, 0xdc, 0x4d, 0xd5, 0xc8, 0xa0, 0xc4, 0xc1, 0xda, 0x65, 0x18, 0x02, 0xe5};
inline constexpr std::uintptr_t Pool = 0x2e9dc30, DerivedVtable = 0x1aaf280, BaseVtable = 0x1bb0708;
inline constexpr std::uintptr_t Tick = 0xa64738, Wrapper = 0x167829c, Interpreter = 0x1677160;
inline constexpr std::uintptr_t DispatchCall = 0x1678a16, DispatchReturn = 0x1678a19;
inline constexpr std::uintptr_t NativeSite = 0x1677613, NativeReturn = 0x167761a;
inline constexpr std::uintptr_t ProgramLookup = 0x16767f4, ProgramTable = 0x2e9af80;
inline constexpr std::uintptr_t ProgramLookupCall = 0x1676891, ProgramLock = 0x2e9b5e0;
inline constexpr std::uintptr_t RegistrationTable = 0x2e9a750, NativeResolver = 0x1676740;
inline constexpr std::uintptr_t BatchResolver = 0x1678a5c, Globals = 0x2e9dd60, ActiveScript = 0x2e9e060;
inline constexpr std::uintptr_t TlsIndex = 0x2fc27b0, TlsActive = 0x2a48, TlsFlag = 0x2a50;
inline constexpr std::uintptr_t GameState = 0x1f7351c, NetworkProgress = 0x28e4b65, NetworkObject = 0x28e4bc8;
inline constexpr std::uintptr_t SessionState = 0xb0f4, TimerEntry = 0xd2a588, TimerBody = 0x3ab7536,
                                TimerValue = 0x2e9e560;
inline constexpr std::uintptr_t TickSlot = 0x18, WrapperSlot = 0x10;
inline constexpr std::uintptr_t ThreadId = 8, ThreadHash = 0xc, ThreadState = 0x10;
inline constexpr std::uintptr_t ProgramHash = 0x58, ProgramNativeCount = 0x2c, ProgramNatives = 0x40;
inline constexpr std::uintptr_t LookupLinks = 0x21, LookupEntries = 0xd8, LookupExtent = 0x8d8;
inline constexpr std::uintptr_t NodeSize = 0xd0, NodeCount = 0x48, NodeHashes = 0x54, NodeHashStride = 0x10,
                                NodeHandlers = 0x10;
inline constexpr unsigned NativeBucketMask = 255, NativeBuckets = 256, NativeEntries = 7, ProgramBucketMask = 31;
struct ScriptPoolHeader {
    std::uintptr_t values;
    std::uint16_t count, capacity;
    std::uint32_t padding;
};
struct ScriptThreadHeader {
    std::uintptr_t vtable;
    std::uint32_t id, hash, state, padding;
};
static_assert(sizeof(ScriptPoolHeader) == 16 && sizeof(ScriptThreadHeader) == 24);
inline constexpr std::uintptr_t ProgressProbe = 0x34fde0d, ActiveProbe = 0x324f91e, StartedProbe = 0x3a4bdb0;
inline constexpr std::uintptr_t LoadingProbe = 0x2e8dba, ActiveCompare = 0x3cb25a3, StartedCompare = 0x3587304;

inline constexpr unsigned char Evidence_progress[]{0x48, 0x8b, 0x01, 0x0f, 0xb6, 0x15,
                                                   0x4e, 0x6d, 0x3e, 0xff, 0x89, 0x10};
inline constexpr unsigned char Evidence_active[]{0x48, 0x8b, 0x0d, 0xa3, 0x52, 0x69, 0xff, 0x33, 0xc0, 0x48, 0x85, 0xc9,
                                                 0x0f, 0x84, 0xb3, 0x83, 0xe7, 0xfd, 0xe9, 0x6e, 0x2c, 0xa6, 0x00};
inline constexpr unsigned char Evidence_started[]{0x48, 0x8b, 0x0d, 0x11, 0x8e, 0xe9, 0xfe, 0x33,
                                                  0xc0, 0x48, 0x85, 0xc9, 0x0f, 0x84, 0xbe, 0xbf,
                                                  0x67, 0xfd, 0xe9, 0x3d, 0xb5, 0xb3, 0xff};
inline constexpr unsigned char Evidence_loading[]{0x8b, 0x05, 0x5c, 0xa7, 0xc8, 0x01, 0xff,
                                                  0xc8, 0x83, 0xf8, 0x02, 0x77, 0x0c};
inline constexpr unsigned char Evidence_activeCompare[]{0x39, 0x81, 0xf4, 0xb0, 0x00, 0x00};
inline constexpr unsigned char Evidence_startedCompare[]{0x83, 0xb9, 0xf4, 0xb0, 0x00, 0x00, 0x05};
inline constexpr unsigned char Evidence_TickBytes[]{0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57,
                                                    0x48, 0x83, 0xec, 0x20, 0x80, 0xb9, 0x4e, 0x01, 0x00, 0x00, 0x00,
                                                    0x8b, 0xfa, 0x48, 0x8b, 0xd9, 0x74, 0x05, 0x8b, 0x41, 0x10};
inline constexpr unsigned char Evidence_CallBytes[]{0xff, 0x50, 0x18};
inline constexpr unsigned char Evidence_LookupBytes[]{0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74,
                                                      0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48,
                                                      0x8b, 0xf9, 0x48, 0x8d, 0x0d, 0xd3, 0x4d, 0x82};
inline constexpr unsigned char Evidence_WrapperBytes[]{0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c,
                                                       0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
                                                       0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x20};
inline constexpr unsigned char Evidence_NativeBytes[]{0x48, 0x8d, 0x4d, 0x97, 0x41, 0xff,
                                                      0xd0, 0x41, 0x83, 0x7f, 0x08, 0x00};
inline constexpr unsigned char Evidence_timerEntry[]{0xe9, 0xa9, 0xcf, 0xd8, 0x02};
inline constexpr unsigned char Evidence_timerBody[]{0x48, 0x8b, 0x11, 0x8b, 0x05, 0x21, 0x70, 0x3e, 0xff, 0x89,
                                                    0x02, 0x48, 0x8d, 0x64, 0x24, 0x08, 0xff, 0x64, 0x24, 0xf8};
inline constexpr unsigned char Evidence_prologue[]{0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c,
                                                   0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
                                                   0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x20};
inline constexpr unsigned char Evidence_lookupPrologue[]{0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74,
                                                         0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48,
                                                         0x8b, 0xf9, 0x48, 0x8d, 0x0d, 0xd3, 0x4d, 0x82};
inline constexpr unsigned char Evidence_nativeSite[]{0x48, 0x8d, 0x4d, 0x97, 0x41, 0xff,
                                                     0xd0, 0x41, 0x83, 0x7f, 0x08, 0x00};
inline constexpr char SignatureProgramLookup[] =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 48 8D 0D ? ? ? ?";
inline constexpr char SignatureProgramLookupCall[] = "48 8D 0D ? ? ? ? E8 ? ? ? ? 8B 13 4C 8D 0D";
inline constexpr char SignatureInterpreterNative[] = "48 8D 4D 97 41 FF D0 41 83 7F 08 00";
inline constexpr char SignatureStoryLoading[] = "8B 05 ? ? ? ? FF C8 83 F8 02 77 0C";
inline constexpr char SignatureStoryNetwork[] = "48 8B 01 0F B6 15 ? ? ? ? 89 10";
inline constexpr char SignatureStoryObject[] = "48 8B 0D ? ? ? ? 33 C0 48 85 C9 0F 84 ? ? ? ? E9 ? ? ? ?";
inline constexpr char SignatureTimerBody[] = "48 8B 11 8B 05 ? ? ? ? 89 02 48 8D 64 24 08 FF 64 24 F8";
} // namespace scripthookv_ce::game::legacy3889
