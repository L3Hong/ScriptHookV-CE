#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
namespace scripthookv_ce::graphics::gamestate3889 {
inline constexpr std::uintptr_t SignatureRva = 0x2c54a8, StateRva = 0x1f7351c;
inline constexpr std::array<unsigned char, 17> Code{0x81, 0x39, 0x5d, 0x6d, 0xff, 0xaf, 0x75, 0x20, 0x83,
                                                    0x3d, 0x65, 0xe0, 0xca, 0x01, 0x05, 0x75, 0x17};
// Do not reuse CPlayerInfo's enum for this global. Values 5/6 retain raw
// telemetry until their meaning is observed independently in the exact build.
enum class Status {
    ReadFailure,
    CodeMismatch,
    TargetMismatch,
    Playing,
    NonPlaying
};
struct Observation {
    Status status{Status::ReadFailure};
    std::uintptr_t address{};
    std::uint32_t value{};
    bool Playing() const noexcept {
        return status == Status::Playing;
    }
    bool Valid() const noexcept {
        return status >= Status::Playing;
    }
};
using Read = bool (*)(void *, std::uintptr_t, void *, std::size_t);
inline Observation Observe(Read read, void *context, std::uintptr_t base) noexcept {
    Observation result{};
    if (!read || base < 0x10000 || base > std::numeric_limits<std::uintptr_t>::max() - StateRva - sizeof(std::uint32_t))
        return result;
    std::array<unsigned char, Code.size()> bytes{};
    if (!read(context, base + SignatureRva, bytes.data(), bytes.size()))
        return result;
    // Authenticate instruction form before reading the displacement. The final
    // +1 accounts for CMP's trailing imm8, not a pointer dereference or byte field.
    for (std::size_t i = 0; i < bytes.size(); ++i)
        if ((i < 10 || i >= 14) && bytes[i] != Code[i]) {
            result.status = Status::CodeMismatch;
            return result;
        }
    std::int32_t displacement{};
    std::memcpy(&displacement, bytes.data() + 10, 4);
    const auto target = static_cast<std::int64_t>(SignatureRva) + 15 + displacement;
    if (target != static_cast<std::int64_t>(StateRva)) {
        result.status = Status::TargetMismatch;
        return result;
    }
    result.address = base + StateRva;
    if (!read(context, result.address, &result.value, sizeof result.value))
        return result;
    result.status = result.value == 0 ? Status::Playing : Status::NonPlaying;
    return result;
}
} // namespace scripthookv_ce::graphics::gamestate3889
