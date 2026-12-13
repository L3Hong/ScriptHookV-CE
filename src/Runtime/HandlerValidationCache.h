#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
namespace scripthookv_ce::runtime {
struct HandlerPageValidation {
    bool allowed{}, readable{};
};
// Within ONE validated owner WAIT entry; no thread/TLS/script/resolver permission
// is cached. A readable-page NX change is NOT detected by the byte probe; the
// next entry queries again, and every invocation remains exception-contained.
struct HandlerValidationToken {
    std::uintptr_t build{}, module{};
    std::uint64_t turn{}, registry{}, lifecycle{};
    bool operator==(const HandlerValidationToken &) const = default;
    bool Valid() const noexcept {
        return build && module && turn && registry && lifecycle;
    }
};
template <std::size_t Capacity = 256> class HandlerValidationCache {
    static_assert(Capacity > 0);
    struct Entry {
        std::uintptr_t address{};
        unsigned char first{};
    };
    std::array<Entry, Capacity> entries_{};
    HandlerValidationToken token_{};

  public:
    struct Result {
        bool allowed{}, hit{};
    };
    void Clear() noexcept {
        entries_ = {};
        token_ = {};
    }
    template <class Validate, class Probe>
    Result Check(HandlerValidationToken token, std::uintptr_t address, Validate validate, Probe probe) noexcept {
        if (!token.Valid() || !address) {
            Clear();
            return {};
        }
        if (token != token_) {
            entries_ = {};
            token_ = token;
        }
        Entry *empty{};
        const auto index = (address >> 4) % Capacity;
        for (std::size_t i = 0; i < Capacity; ++i) {
            auto &e = entries_[(index + i) % Capacity];
            if (!e.address) {
                if (!empty)
                    empty = &e;
                continue;
            }
            if (e.address == address) {
                unsigned char first{};
                if (!probe(address, first)) {
                    e = {};
                    return {};
                }
                if (first == e.first)
                    return {true, true};
                e = {};
                empty = &e;
                break;
            }
        }
        const auto verdict = validate(address);
        if (!verdict.allowed)
            return {};
        if (!verdict.readable)
            return {true, false};
        unsigned char first{};
        // Execute-only pages can be valid but unreadable: accept cold, never cache.
        if (!probe(address, first))
            return {};
        if (empty)
            *empty = {address, first};
        else
            entries_[index] = {address, first};
        return {true, false};
    }
};
} // namespace scripthookv_ce::runtime
