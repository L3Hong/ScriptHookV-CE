#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <cstring>
namespace scripthookv_ce::game::legacy3889::pools {
// Verified leaf shape in the GUID getter (167E42C) and adjacent getter
// (167E881) in both exact 3889 dumps: MOV EAX,[RIP+disp32]; RET.
// This decodes a value read, never executes an arbitrary virtual method.
inline bool DecodeComponentTypeGetter(const std::array<unsigned char, 7> &code, std::uintptr_t getter,
                                      std::uintptr_t image, std::size_t imageBytes, std::uintptr_t &data) noexcept {
    if (code[0] != 0x8b || code[1] != 0x05 || code[6] != 0xc3 || !image || imageBytes > UINTPTR_MAX - image ||
        getter < image || getter - image >= imageBytes || imageBytes < 7 || getter - image > imageBytes - 7)
        return false;
    std::int32_t displacement{};
    std::memcpy(&displacement, code.data() + 2, 4);
    const auto rva = static_cast<std::int64_t>(getter - image) + 6 + displacement;
    if (rva < 0 || imageBytes < 4 || static_cast<std::uint64_t>(rva) > imageBytes - 4)
        return false;
    data = image + static_cast<std::uintptr_t>(rva);
    return true;
}
} // namespace scripthookv_ce::game::legacy3889::pools
