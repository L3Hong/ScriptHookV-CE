#pragma once
#include "NativeTranslation.h"
#include <array>
#include <bit>
#include <span>
namespace scripthookv_ce::runtime::nativeabi {
// Original DLL SHA256 126be57c...: initializer RVA 0x1090 inserts exactly
// these 19 incoming hashes into the tree consulted by nativeCall RVA 0xe4d0.
// This is separate from hash translation. No aliases are added to this set.
inline constexpr std::array<std::uint64_t, 19> ControlHashes{
    0x1cea6bfdf248e5d9ull, 0xf3a21bcd95725a4aull, 0x648ee3e7f38877ddull, 0x580417101ddb492full, 0x50f940259d3841e6ull,
    0xd95e79e8686d2c27ull, 0xec3c9b8d5327b563ull, 0x5b84d09cec5209c5ull, 0xe8a25867fba3b05eull, 0xe2587f8cbbd87b1dull,
    0xfb6c4072e9a32e92ull, 0x91aef906bca88877ull, 0x305c8dcd79da8b0full, 0x11e65974a982637cull, 0x4f8a26a890fd62fbull,
    0x0499d7b09fc9b407ull, 0xede476e5ee29edb1ull, 0xfe99b66d079cf6bcull, 0x351220255d64c155ull};
inline void Adjust(translation::Profile profile, std::uint64_t incoming, std::span<std::uint64_t> args) noexcept {
    if (profile != translation::Profile::Legacy3889 || args.size() < 2)
        return;
    bool member = false;
    for (auto hash : ControlHashes)
        member |= incoming == hash;
    const auto value = static_cast<std::uint32_t>(args[1]);
    if (!member || std::bit_cast<std::int32_t>(value) <= 256)
        return;
    // ADD EAX,0x25; MOVSXD RCX,EAX: wrap as uint32, then sign-extend.
    // Avoid C++ signed-overflow UB at INT_MAX; discard the old upper dword.
    args[1] = static_cast<std::uint64_t>(static_cast<std::int64_t>(std::bit_cast<std::int32_t>(value + 37u)));
}
} // namespace scripthookv_ce::runtime::nativeabi
