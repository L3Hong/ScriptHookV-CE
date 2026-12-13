#pragma once
#include <atomic>
#include <cstdint>
namespace scripthookv_ce::runtime {
// Workers invalidate owner-local cache data by publishing an epoch only.
inline std::atomic<std::uint64_t> nativeValidationEpoch{1};
inline void InvalidateNativeValidation() noexcept {
    nativeValidationEpoch.fetch_add(1, std::memory_order_acq_rel);
}
} // namespace scripthookv_ce::runtime
