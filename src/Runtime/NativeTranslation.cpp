#include "NativeTranslation.h"
#include <algorithm>
namespace scripthookv_ce::runtime::translation {
namespace {
#include "NativeTranslation3889.inc"
}
std::span<const Pair> EvidencePairs() noexcept {
    return Legacy3889Pairs;
}
Result Translate(std::uint64_t hash, Profile profile) noexcept {
    if (profile != Profile::Legacy3889)
        return {0, Status::UnsupportedBuild};
    if (!hash)
        return {0, Status::InvalidHash};
    const auto pairs = EvidencePairs();
    const auto it = std::lower_bound(pairs.begin(), pairs.end(), hash,
                                     [](const Pair &pair, std::uint64_t value) { return pair.input < value; });
    if (it == pairs.end() || it->input != hash)
        return {hash, Status::UnknownPassthrough};
    return {it->output, it->output == hash ? Status::KnownUnchanged : Status::Mapped};
}
} // namespace scripthookv_ce::runtime::translation
