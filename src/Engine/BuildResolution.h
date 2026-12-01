#pragma once

#include "GameImage.h"
#include "GameBuildContext.h"
#include "BuildProfile.h"

namespace scripthookv_ce::game {
struct Report {
    std::optional<GameBuildContext> context;
    std::vector<std::string> diagnostics;
};

inline std::optional<std::uintptr_t> Relative(const Image &image, std::uintptr_t rva,
                                              std::span<const unsigned char> opcode, unsigned length) {
    if (length != opcode.size() + 4 || !image.In(rva, length, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ))
        return {};
    unsigned char bytes[16]{};
    if (length > sizeof bytes || !image.Read(rva, bytes, length) || std::memcmp(bytes, opcode.data(), opcode.size()))
        return {};
    std::int32_t displacement{};
    std::memcpy(&displacement, bytes + opcode.size(), 4);
    const auto target = static_cast<std::int64_t>(rva) + length + displacement;
    if (target < 0 || static_cast<std::uint64_t>(target) >= image.bytes.size())
        return {};
    return static_cast<std::uintptr_t>(target);
}

} // namespace scripthookv_ce::game
