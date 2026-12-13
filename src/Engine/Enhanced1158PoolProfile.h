#pragma once
#include "Enhanced1158NativeProfile.h"
#include <bit>
#include <string_view>
namespace scripthookv_ce::game::enhanced1158::pools {
enum class Kind {
    Peds,
    Vehicles,
    Objects,
    Pickups
};
inline constexpr std::uintptr_t Guid = 0x2e96950, Vehicles = 0x435f240, Peds = 0x434a920, Objects = 0x4476d70,
                                Pickups = 0x4454d80;
inline constexpr std::uintptr_t ToHandle = 0x149200, Allocator = 0x1492d0, ToAddress = 0x1494b0, GuidVtable = 0x248f4a0,
                                ComponentType = 0x2e96974;
struct EncodedRoot {
    std::uint64_t initialized{}, value{}, key{};
    bool operator==(const EncodedRoot &) const = default;
};
enum class Encoding {
    GuidOrPed,
    Object,
    Pickup
};
inline std::uintptr_t Decode(const EncodedRoot &root, Encoding encoding) noexcept {
    if (!(root.initialized & 1))
        return 0;
    const auto key = std::rotl(root.key, encoding == Encoding::Pickup ? 31 : 30);
    auto value = root.value ^ key;
    if (encoding == Encoding::GuidOrPed)
        value = std::rotl(std::rotl(value, 32), static_cast<int>((key & 31) + 2));
    else
        value = std::rotl(std::rotl(value, static_cast<int>((key & 31) + (encoding == Encoding::Object ? 3 : 5))), 32);
    return static_cast<std::uintptr_t>(~value);
}
// Enhanced objects have a vtable before the allocator metadata. Strides are
// read from the Enhanced header, never inherited from Legacy entity sizes.
struct Header {
    std::uintptr_t vtable{}, storage{}, flags{};
    std::uint32_t capacity{}, stride{};
    std::int32_t head{}, tail{};
    std::uint32_t used{}, reserved{};
    bool operator==(const Header &) const = default;
};
static_assert(sizeof(Header) == 0x30 && offsetof(Header, storage) == 8 && offsetof(Header, stride) == 0x1c);
struct CodeDigest {
    std::uintptr_t rva;
    std::size_t size;
    std::string_view sha256;
};
inline constexpr std::array<CodeDigest, 8> Code{
    {{ToHandle, 207, "fe0860ae1ded962b811ea216d736cd591584643d9dd1c2dece7ebd554fd0c70c"},
     {Allocator, 223, "a3e30328c85c150450a501ea7215a355f648e9ab311cac8e3cd3ee0cba24c6f4"},
     {ToAddress, 179, "36a855149dcc9fb1802a3b15e4ee17b0a3fecc0e2c1a8eefe6051844bdc80001"},
     {0x791650, 257, "89de922ac3245cb31410836a43f34f0615469adfecfa2c8cee78ea1f04a1b32e"},
     {0x75b1, 176, "3a0eda03030a183965802751703733a0f905b7be7903647f2366ec65b8cb9b66"},
     {0x4edb, 163, "28c5c038cd459748c7255801ce2c405fc877dd9113f058ba13ea5e7f78805dd2"},
     {0x4db400, 125, "7b6270a7764e385d36e9d5de520b2c36680197e81bf9ea6a5fb9cc265b55a50e"},
     {0x45da4a, 167, "a28e22ea3cac938185a50237878b29ff17130b536863c1c27cbf8870f63ff0cc"}}};
} // namespace scripthookv_ce::game::enhanced1158::pools
