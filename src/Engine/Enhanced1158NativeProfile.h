#pragma once

#include "scripthookv_ce/common.h"

namespace scripthookv_ce::game::enhanced1158 {
inline constexpr std::uint32_t Build = 1158;
inline constexpr std::uint32_t ImageSize = 0x5b45200;
inline constexpr std::uint32_t Timestamp = 0x6aa45f10;
inline constexpr std::array<std::uint8_t, 32> Fingerprint{
    0xb4, 0x8e, 0x80, 0xf5, 0xfc, 0x89, 0x9e, 0xb8, 0x9e, 0x5d, 0xcc, 0x9f, 0x3b, 0x68, 0xe9, 0x55,
    0x1c, 0xc8, 0xdc, 0xfa, 0xc7, 0x8b, 0x2a, 0x94, 0x0b, 0x20, 0x7e, 0x56, 0x9e, 0x99, 0x87, 0xea};
inline constexpr std::uintptr_t NativeResolver = 0x91bf20;
inline constexpr std::uintptr_t RegistrationReference = 0x91bf39;
inline constexpr std::uintptr_t RegistrationTable = 0x3ed4c20;

inline bool Matches(const BuildInfo &build) noexcept {
    return build.valid && build.family == GameFamily::Enhanced && build.build == Build &&
           build.imageSize == ImageSize && build.timestamp == Timestamp && build.sha256 == Fingerprint;
}
} // namespace scripthookv_ce::game::enhanced1158
