#pragma once
#include <cstdint>
namespace scripthookv_ce::graphics {
// Worker-owned; callers serialize with activation shutdown. No memory access,
// allocation, hooks or sleeping occurs here.
struct DecodedProbeReadiness {
    enum class Result {
        Waiting,
        Ready,
        Timeout
    };
    std::uint64_t deadline{}, next{};
    unsigned consecutive{};
    void Begin(std::uint64_t now, unsigned timeout) noexcept {
        deadline = now + timeout;
        next = now;
        consecutive = 0;
    }
    bool Due(std::uint64_t now) const noexcept {
        return now >= next;
    }
    Result Observe(std::uint64_t now, bool decoded) noexcept {
        if (now >= deadline)
            return Result::Timeout;
        if (!Due(now))
            return Result::Waiting;
        next = now + 250;
        consecutive = decoded ? consecutive + 1 : 0;
        return consecutive >= 3 ? Result::Ready : Result::Waiting;
    }
};
} // namespace scripthookv_ce::graphics
