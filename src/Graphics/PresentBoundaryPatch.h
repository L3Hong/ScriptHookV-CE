#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
namespace scripthookv_ce::graphics {
// Exact six-byte replacement encoding only; deliberately NO memory writer.
// A future installer must independently hold execution/lifetime exclusion,
// authenticate the entire game body, and own an immutable, pinned, read-only
// pointer cell containing the pinned bridge entry. A plan is not permission.
struct PresentBoundaryPatch final {
    static constexpr std::array<unsigned char, 6> Expected{0x48, 0x8b, 0x01, 0xff, 0x50, 0x40};
    std::uintptr_t site{}, cell{}, resume{};
    std::array<unsigned char, 6> original{}, installed{};
    // Snapshot equality is NOT ownership, quiescence or restoration authority.
    enum class State {
        OriginalBytes,
        InstalledBytes,
        Conflict
    };
    State Inspect(std::span<const unsigned char> current) const noexcept {
        if (current.size() != original.size())
            return State::Conflict;
        if (std::equal(current.begin(), current.end(), original.begin()))
            return State::OriginalBytes;
        if (std::equal(current.begin(), current.end(), installed.begin()))
            return State::InstalledBytes;
        return State::Conflict;
    }
    static std::optional<PresentBoundaryPatch> Encode(std::uintptr_t site, std::uintptr_t cell,
                                                      std::span<const unsigned char> observed) noexcept {
        if (!site || !cell || cell % alignof(std::uintptr_t) || site > std::numeric_limits<std::uintptr_t>::max() - 6 ||
            observed.size() != Expected.size() || !std::equal(observed.begin(), observed.end(), Expected.begin()))
            return std::nullopt;
        const auto resume = site + 6;
        std::int64_t delta{};
        if (cell >= resume) {
            const auto distance = cell - resume;
            if (distance > INT32_MAX)
                return std::nullopt;
            delta = static_cast<std::int64_t>(distance);
        } else {
            const auto distance = resume - cell;
            if (distance > std::uint64_t{INT32_MAX} + 1)
                return std::nullopt;
            delta = -static_cast<std::int64_t>(distance);
        }
        PresentBoundaryPatch plan{site, cell, resume, Expected, {0xff, 0x15, 0, 0, 0, 0}};
        const auto displacement = static_cast<std::uint32_t>(delta);
        for (unsigned i = 0; i < 4; ++i)
            plan.installed[2 + i] = static_cast<unsigned char>(displacement >> (8 * i));
        return plan;
    }
};
} // namespace scripthookv_ce::graphics
