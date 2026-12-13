#include "NativeTranslation.h"
namespace scripthookv_ce::runtime::translation {
std::span<const Pair> EvidencePairs() noexcept { return {}; }
Result Translate(std::uint64_t hash, Profile) noexcept {
    return {0, hash ? Status::UnsupportedBuild : Status::InvalidHash};
}
} // Historical data source intentionally absent. NativeRuntime uses SHCE only.
