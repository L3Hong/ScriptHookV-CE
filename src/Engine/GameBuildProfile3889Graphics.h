#pragma once
#include "GameBuildProfile3889.h"
namespace scripthookv_ce::game::legacy3889::graphics {
// Build eligibility is not permission: INI, exact image/code/caller/output and
// fresh presentation checks are still required before any callback.
inline constexpr bool LiveBindingEnabled = true;
inline constexpr std::uintptr_t SwapChain = 0x2c76af8, SwapChainAlias = 0x2c76438;
inline constexpr std::uintptr_t Device = 0x2c76848, ImmediateContext = 0x2c76850;
inline constexpr std::uintptr_t GraphicsOwnerToken = 0x1e484a8, GraphicsLock = 0x2cac4b8;
inline constexpr std::uintptr_t ContextWrapper = 0x1e46100;
inline constexpr std::uintptr_t TlsOwnerToken = 0x22e0, TlsContext = 0x23a0, TlsDepth = 0x23d8;
// These are decoded *archived memory-image* references, not retail file code.
// The fingerprinted retail .text contains c680624ac9de at CreatorCall, also
// observed during startup in 15271ee. Do not accept that sequence as a CALL or
// infer readiness from the disk fingerprint. Exact decoded probes remain required.
inline constexpr std::uintptr_t CreatorSlot = 0x2ca7b18, CreatorCall = 0x13e45c5, CreatorReturn = 0x13e45cb;
inline constexpr std::uintptr_t PresentReturnTest = 0x13d36b4, PresentReturnContext = 0x13d4dcc,
                                PresentReturn = 0x13dd0f2;
// Two fingerprinted archived decoded images agree; not a runtime exclusion lease.
inline constexpr std::uintptr_t PresentBoundary = PresentReturn - 6;
inline constexpr std::array<std::uint8_t, 32> NormalizedPresentBodySha256{
    0xf7, 0xc4, 0x74, 0xfc, 0xed, 0x21, 0xcd, 0x87, 0x9c, 0xad, 0xab, 0x97, 0x4f, 0x45, 0x75, 0xde,
    0xc2, 0xb0, 0xc4, 0x87, 0x66, 0xfa, 0xca, 0x40, 0x92, 0xa5, 0xae, 0xaf, 0xa9, 0x12, 0x0b, 0x85};
struct ActivationProbe {
    std::uintptr_t rva;
    std::array<unsigned char, 7> bytes;
    unsigned size;
};
inline constexpr ActivationProbe ActivationProbes[]{{CreatorCall, {0xff, 0x15, 0x4d, 0x35, 0x8c, 0x01}, 6},
                                                    {0x13e578d, {0x48, 0x89, 0x05, 0x84, 0x23, 0x8c, 0x01}, 7},
                                                    {0x13e4594, {0x48, 0x8d, 0x05, 0x5d, 0x25, 0x89, 0x01}, 7},
                                                    {0x13e4586, {0x48, 0x8d, 0x05, 0xbb, 0x22, 0x89, 0x01}, 7},
                                                    {0x13e4568, {0x48, 0x8d, 0x05, 0xe1, 0x22, 0x89, 0x01}, 7},
                                                    {0x13d4d80, {0x48, 0x39, 0x05, 0x21, 0x37, 0xa7, 0x00}, 7}};
} // namespace scripthookv_ce::game::legacy3889::graphics
