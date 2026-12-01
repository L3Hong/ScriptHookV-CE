#pragma once
#include <windows.h>
#include <cstdint>
#include <array>
#include <cstddef>
#include <string_view>

namespace scripthookv_ce {
inline constexpr std::uint32_t kAbiMajor = 1;
inline constexpr std::uint32_t kAbiMinor = 0;

enum class GameFamily : std::uint8_t {
    Unknown,
    Legacy,
    Enhanced
};
enum class RuntimeState : std::uint8_t {
    Starting,
    Ready,
    Unsupported,
    ShuttingDown
};

struct BuildInfo {
    GameFamily family{GameFamily::Unknown};
    std::uint32_t build{0};
    std::uint64_t imageSize{0};
    std::uint64_t timestamp{0};
    std::array<std::uint8_t, 32> sha256{};
    bool valid{false};
};
} // namespace scripthookv_ce
