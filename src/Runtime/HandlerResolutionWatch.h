#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
namespace scripthookv_ce::runtime {
// Observe FRESH outputs, never substitute one. Overflow invalidates permission
// caching conservatively for each unseen hash, rather than losing changes.
template <std::size_t Capacity = 4096> class HandlerResolutionWatch {
    struct Entry {
        std::uint64_t hash{};
        std::uintptr_t handler{};
        bool used{};
    };
    std::array<Entry, Capacity> entries_{};
    std::uint64_t generation_{};

  public:
    bool Changed(std::uint64_t hash, std::uintptr_t handler, std::uint64_t generation) noexcept {
        if (generation_ != generation) {
            entries_ = {};
            generation_ = generation;
        }
        const auto start = (hash ^ (hash >> 32)) % Capacity;
        for (std::size_t i = 0; i < Capacity; ++i) {
            auto &e = entries_[(start + i) % Capacity];
            if (!e.used) {
                e = {hash, handler, true};
                return false;
            }
            if (e.hash == hash) {
                const bool changed = e.handler != handler;
                e.handler = handler;
                return changed;
            }
        }
        return true;
    }
};
} // namespace scripthookv_ce::runtime
