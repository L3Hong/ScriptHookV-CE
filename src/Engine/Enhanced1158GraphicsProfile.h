#pragma once
#include <array>
#include <span>
#include <cstring>
#include <cstdint>
namespace scripthookv_ce::game::enhanced1158::presentation {
inline constexpr std::uintptr_t QueueSlot = 0x4e87b28, ChainSlot = 0x4e87ac0, ExecuteReturn = 0x1e9d395,
                                ExecuteBatchReturn = 0x1e7b1b6, ExecuteSingleReturn = 0x1e7ec43,
                                PresentReturn = 0x1e7b330;
inline constexpr std::array<std::uintptr_t, 19> QueueMethods{
    0x66030, 0x61b40,  0x606f0,  0x89f30,  0xe2b20, 0xec750, 0xa16c0, 0xa33c0, 0x26ba0, 0x10cf30,
    0x3f890, 0x10dc50, 0x10ce10, 0x10d1f0, 0x14450, 0x6c3b0, 0x64a20, 0x6e550, 0x6ed60};
inline constexpr std::array<std::uintptr_t, 20> ChainMethods{
    0x28b00, 0x28bb0, 0x28d80, 0x21f40, 0x21f50, 0x21f60, 0x21f70, 0x29080, 0x29090, 0x29550,
    0x29600, 0x23750, 0x29cc0, 0x2a0e0, 0x22100, 0x23780, 0x23790, 0x22130, 0x2a760, 0x28400};
template <std::size_t N> struct InterfaceProfile {
    std::uint32_t imageSize;
    std::uintptr_t tableRva;
    std::array<std::uintptr_t, N> methods;
};
// Additional system D3D12Core interface observed in Enhanced 1158.16 on
// 2026-12-12. All 19 live method RVAs independently match the on-disk .rdata
// table in SHA256 5cda8f28cb1f909b45ad2415e755e2b093bdbcc3c4fee65a134059cdadf3fd18.
// Retain the original interface; do not accept a size-only or partial match.
inline constexpr std::array<InterfaceProfile<19>, 2> QueueProfiles{{
    {0x351000, 0x24bab8, QueueMethods},
    {0x34f000, 0x249ab8,
     {0x65db0, 0x618c0, 0x60470, 0x89d90, 0xe1860, 0xeb490, 0xa0860,
      0xa2560, 0x2c8c0, 0x10b6c0, 0x39820, 0x10c3e0, 0x10b5a0,
      0x10b980, 0x14430, 0x6bda0, 0x647a0, 0x6dff0, 0x6e800}}
}};
inline constexpr InterfaceProfile<20> ChainProfile{0x89000, 0x66328, ChainMethods};
template <std::size_t N>
inline bool InterfaceMatches(const InterfaceProfile<N> &profile, std::uintptr_t base, std::uint32_t imageSize,
                             std::uintptr_t table, const std::array<std::uintptr_t, N> &methods) noexcept {
    if (!base || imageSize != profile.imageSize || base > UINTPTR_MAX - imageSize ||
        profile.tableRva >= imageSize || table != base + profile.tableRva)
        return false;
    for (std::size_t i = 0; i < N; ++i)
        if (profile.methods[i] >= imageSize || methods[i] != base + profile.methods[i])
            return false;
    return true;
}
inline constexpr unsigned char PresentBytes[]{0x48, 0x8b, 0x0d, 0x9d, 0xc7, 0,    3,    0x41, 0x8b, 0x55,
                                              8,    0x48, 0x8b, 1,    0x41, 0x89, 0xf0, 0xff, 0x50, 0x40};
inline constexpr unsigned char ExecuteBytes[]{0x48, 0x8b, 0x0d, 0xa1, 0xa7, 0xfe, 2,    0x48, 0x8b, 1,   0xba,
                                              1,    0,    0,    0,    0x49, 0x89, 0xf8, 0xff, 0x50, 0x50};
// Live-observed multi-command-list submission in GTA5_Enhanced.exe (1.0.1158.16):
// mov rcx,[rsp+0x30]; mov rax,[rcx]; mov edx,r14d; lea r8,[rsp+0x1080]; call [rax+0x50]
inline constexpr unsigned char ExecuteBatchBytes[]{0x48, 0x8b, 0x4c, 0x24, 0x30, 0x48, 0x8b, 0x01, 0x44, 0x89, 0xf2,
                                                   0x4c, 0x8d, 0x84, 0x24, 0x80, 0x10, 0x00, 0x00, 0xff, 0x50, 0x50};
// Live-observed close+execute single-command-list submission in GTA5_Enhanced.exe (1.0.1158.16):
// mov [rsp+0x38],rcx; mov rax,[rcx]; call [rax+0x48]; mov rcx,[r12]; mov rax,[rcx];
// lea r8,[rsp+0x38]; mov edx,1; call [rax+0x50]
inline constexpr unsigned char ExecuteSingleBytes[]{0x48, 0x89, 0x4c, 0x24, 0x38, 0x48, 0x8b, 0x01, 0xff, 0x50, 0x48,
                                                    0x49, 0x8b, 0x0c, 0x24, 0x48, 0x8b, 0x01, 0x4c, 0x8d, 0x44, 0x24,
                                                    0x38, 0xba, 0x01, 0x00, 0x00, 0x00, 0xff, 0x50, 0x50};
inline constexpr unsigned char BufferIndexBytes[]{0x48, 0x8b, 0x0d, 0x27, 0x0b, 0xff, 2,    0x48, 0x85, 0xc9, 0x74,
                                                  0x0f, 0x48, 0x8b, 1,    0xff, 0x90, 0x20, 1,    0,    0};
// IDXGIFactory2::CreateSwapChainForHwnd: RDX is the queue global and the
// stack output argument is the chain global, in both creation paths.
inline constexpr unsigned char CreateBytes[]{0x48, 0x8b, 0x15, 0xbb, 0x72, 0,    3,    0x48, 0x8b, 0x18, 0x48,
                                             0x8d, 0x0d, 0x49, 0x72, 0,    3,    0x48, 0x89, 0x4c, 0x24, 0x30,
                                             0x0f, 0x57, 0xf6, 0x0f, 0x11, 0x74, 0x24, 0x20, 0x4c, 0x8d, 0x0d,
                                             0xe5, 0x71, 0,    3,    0x48, 0x89, 0xc1, 0xff, 0x53, 0x78};
inline constexpr unsigned char RecreateBytes[]{0x48, 0x8b, 0x15, 0x64, 0xdb, 0,    3,    0x48, 0x8b, 0x30, 0x48,
                                               0x8d, 0x0d, 0xf2, 0xda, 0,    3,    0x48, 0x89, 0x4c, 0x24, 0x30,
                                               0x0f, 0x57, 0xc0, 0x0f, 0x11, 0x44, 0x24, 0x20, 0x4c, 0x8d, 0x0d,
                                               0x8e, 0xda, 0,    3,    0x48, 0x89, 0xc1, 0xff, 0x56, 0x78};
// Verified installed Windows 11 dxgi.dll Present-internal ExecuteCommandLists call site:
// SizeOfImage=0x143000, TimeDateStamp=0xa95b76fb, RVA 0x5228..0x524a:
// mov rcx,[rdi+0x200]; lea r8,[rsp+0x50]; mov [rsp+0x50],rbx; mov edx,1;
// mov rax,[rcx]; mov rax,[rax+0x50]; call _guard_dispatch_icall_nop (rel32=0x000cadc6)
inline constexpr std::uint32_t DxgiImageSize = 0x143000;
inline constexpr std::uintptr_t DxgiExecuteProbeRva = 0x5228, DxgiExecuteReturn = 0x524a;
inline constexpr unsigned char DxgiExecuteBytes[]{0x48, 0x8b, 0x8f, 0x00, 0x02, 0x00, 0x00, 0x4c, 0x8d, 0x44, 0x24, 0x50,
                                                  0x48, 0x89, 0x5c, 0x24, 0x50, 0xba, 0x01, 0x00, 0x00, 0x00, 0x48, 0x8b,
                                                  0x01, 0x48, 0x8b, 0x40, 0x50, 0xe8, 0xc6, 0xad, 0x0c, 0x00};
// Current system DXGI: image 0x142000, timestamp 0x8bbaf764,
// SHA256 a094cbad0f30802eff05fca7299e704d7dc7b54b1696eb0a504b9312598a1cd3.
// Same decoded receiver/ExecuteCommandLists slot/CFG contract, re-attested at
// 0x4f58..0x4f7a. Historical 0x524a is not assumed valid on this module.
inline constexpr std::uint32_t CurrentDxgiImageSize = 0x142000;
inline constexpr std::uintptr_t CurrentDxgiExecuteProbeRva = 0x4f58, CurrentDxgiExecuteReturn = 0x4f7a;
inline constexpr unsigned char CurrentDxgiExecuteBytes[]{
    0x48, 0x8b, 0x8f, 0x00, 0x02, 0x00, 0x00, 0x4c, 0x8d, 0x44, 0x24, 0x50,
    0x48, 0x89, 0x5c, 0x24, 0x50, 0xba, 0x01, 0x00, 0x00, 0x00, 0x48, 0x8b,
    0x01, 0x48, 0x8b, 0x40, 0x50, 0xe8, 0x96, 0xa0, 0x0c, 0x00};
struct DxgiExecuteProfile {
    std::uint32_t imageSize;
    std::uintptr_t probeRva, returnRva;
    std::span<const unsigned char> bytes;
};
inline constexpr std::array<DxgiExecuteProfile, 2> DxgiExecuteProfiles{{
    {DxgiImageSize, DxgiExecuteProbeRva, DxgiExecuteReturn, DxgiExecuteBytes},
    {CurrentDxgiImageSize, CurrentDxgiExecuteProbeRva, CurrentDxgiExecuteReturn, CurrentDxgiExecuteBytes}}};
struct Probe {
    std::uintptr_t rva;
    std::span<const unsigned char> bytes;
};
inline constexpr std::array<Probe, 7> Probes{{{0x1e7b31c, PresentBytes},
                                              {0x1e9d380, ExecuteBytes},
                                              {0x1e7b1a0, ExecuteBatchBytes},
                                              {0x1e7ec24, ExecuteSingleBytes},
                                              {0x1e96f92, BufferIndexBytes},
                                              {0x1e80866, CreateBytes},
                                              {0x1e79fbd, RecreateBytes}}};
inline bool IsGameExecuteReturn(std::uintptr_t base, std::uintptr_t caller) noexcept {
    if (!base)
        return false;
    return caller == base + ExecuteReturn || caller == base + ExecuteBatchReturn ||
           caller == base + ExecuteSingleReturn;
}
inline std::uintptr_t AttestedDxgiExecuteCaller(std::uintptr_t dxgiBase, std::uint32_t dxgiSize,
                                              bool (*read)(void *, std::uintptr_t, void *, std::size_t),
                                              void *context = nullptr) noexcept {
    if (!read || !dxgiBase || dxgiBase > UINTPTR_MAX - dxgiSize)
        return 0;
    for (const auto &profile : DxgiExecuteProfiles) {
        if (dxgiSize != profile.imageSize)
            continue;
        if (profile.probeRva >= dxgiSize || profile.bytes.size() > dxgiSize - profile.probeRva ||
            profile.returnRva != profile.probeRva + profile.bytes.size())
            return 0;
        std::array<unsigned char, 64> actual{};
        if (profile.bytes.size() > actual.size() ||
            !read(context, dxgiBase + profile.probeRva, actual.data(), profile.bytes.size()) ||
            std::memcmp(actual.data(), profile.bytes.data(), profile.bytes.size()) != 0)
            return 0;
        std::int32_t rel{};
        std::memcpy(&rel, actual.data() + profile.bytes.size() - 4, 4);
        const auto target = static_cast<std::int64_t>(profile.returnRva) + rel;
        if (target <= 0 || static_cast<std::uint64_t>(target) >= dxgiSize)
            return 0;
        return dxgiBase + profile.returnRva;
    }
    return 0;
}
inline bool DxgiExecuteEvidence(std::uintptr_t dxgiBase, std::uint32_t dxgiSize,
                                bool (*read)(void *, std::uintptr_t, void *, std::size_t),
                                void *context = nullptr) noexcept {
    return AttestedDxgiExecuteCaller(dxgiBase, dxgiSize, read, context) != 0;
}
inline bool QualifiedExecuteCaller(std::uintptr_t gameBase, std::uintptr_t dxgiExecuteCaller, std::uintptr_t caller,
                                   bool insidePresent) noexcept {
    if (IsGameExecuteReturn(gameBase, caller))
        return true;
    return insidePresent && dxgiExecuteCaller && caller == dxgiExecuteCaller;
}
inline bool Evidence(std::uintptr_t base, bool (*read)(void *, std::uintptr_t, void *, std::size_t),
                     void *context = nullptr) noexcept {
    for (const auto &probe : Probes) {
        std::array<unsigned char, 64> actual{};
        if (!read || !base || probe.bytes.size() > actual.size() ||
            base > UINTPTR_MAX - probe.rva - probe.bytes.size() ||
            !read(context, base + probe.rva, actual.data(), probe.bytes.size()) ||
            std::memcmp(actual.data(), probe.bytes.data(), probe.bytes.size()))
            return false;
    }
    return true;
}
} // namespace scripthookv_ce::game::enhanced1158::presentation
