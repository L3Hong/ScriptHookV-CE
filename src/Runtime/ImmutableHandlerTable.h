#pragma once
#include <cstdint>
#include <span>
#include <unordered_map>
namespace scripthookv_ce::runtime {
// Built on the owner at resolver installation, then immutable. Contains code
// addresses in the pinned game image, never borrowed registration-node pointers.
template<class Handler> class ImmutableHandlerTable {
    std::unordered_map<std::uint64_t, Handler> handlers_;
  public:
    template<class Record, class Resolve>
    void Build(std::span<const Record> records, Resolve resolve) {
        handlers_.reserve(records.size());
        for (const auto &record : records) {
            if (!record.targetHash) continue;
            auto [entry, inserted] = handlers_.try_emplace(record.targetHash, nullptr);
            if (inserted) entry->second = resolve(record.targetHash);
        }
    }
    Handler Find(std::uint64_t hash) const noexcept {
        const auto entry = handlers_.find(hash);
        return entry == handlers_.end() ? nullptr : entry->second;
    }
};
} // namespace scripthookv_ce::runtime
