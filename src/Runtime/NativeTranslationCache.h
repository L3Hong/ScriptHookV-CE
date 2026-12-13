#pragma once
#include "NativeTranslation.h"
#include <array>
namespace scripthookv_ce::runtime {
// Translation data is immutable. This cache contains no handler or permission.
template <std::size_t Capacity = 1024> class NativeTranslationCache {
    static_assert(Capacity && !(Capacity & (Capacity - 1)));
    struct Entry {
        std::uint64_t hash{}, epoch{};
        translation::Profile profile{};
        translation::Result result{};
        bool valid{};
    };
    std::array<Entry, Capacity> entries_{};

  public:
    template <class Resolve>
    translation::Result Get(std::uint64_t hash, translation::Profile profile, std::uint64_t epoch, Resolve resolve,
                            bool *hit = nullptr) noexcept {
        auto &entry = entries_[(hash ^ (hash >> 32)) & (Capacity - 1)];
        if (entry.valid && entry.hash == hash && entry.profile == profile && entry.epoch == epoch) {
            if (hit)
                *hit = true;
            return entry.result;
        }
        if (hit)
            *hit = false;
        entry = {hash, epoch, profile, resolve(hash, profile), true};
        return entry.result;
    }
};
} // namespace scripthookv_ce::runtime
