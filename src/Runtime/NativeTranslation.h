#pragma once
#include <cstdint>
#include <span>
namespace scripthookv_ce::runtime::translation {
enum class Profile {
    Unsupported,
    Legacy3889,
    Enhanced1158_16
};
enum class Status {
    Mapped,
    KnownUnchanged,
    UnknownPassthrough,
    UnsupportedBuild,
    InvalidHash
};
struct Pair {
    std::uint64_t input, output;
};
struct Result {
    std::uint64_t hash{};
    Status status{Status::UnsupportedBuild};
    bool PermitsLookup() const noexcept {
        return status == Status::Mapped || status == Status::KnownUnchanged || status == Status::UnknownPassthrough;
    }
};
Result Translate(std::uint64_t, Profile) noexcept;
std::span<const Pair> EvidencePairs() noexcept;
} // namespace scripthookv_ce::runtime::translation
