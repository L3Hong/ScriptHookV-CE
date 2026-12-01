#pragma once
#include <cstdint>
namespace scripthookv_ce::graphics {
// Existing serialized worker owns this gate. A separate, non-renewing deadline
// bounds loading; the graphics deadline is not started or consumed here.
struct GameplayReadiness {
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
    Result Observe(std::uint64_t now, bool allowed) noexcept {
        if (now >= deadline)
            return Result::Timeout;
        if (!Due(now))
            return Result::Waiting;
        next = now + 250;
        consecutive = allowed ? consecutive + 1 : 0;
        return consecutive >= 3 ? Result::Ready : Result::Waiting;
    }
};
} // namespace scripthookv_ce::graphics
