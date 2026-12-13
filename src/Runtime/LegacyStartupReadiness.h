#pragma once
#include <cstdint>

namespace scripthookv_ce::runtime::story3889 {
enum class InstructionEvidence { Verified, Unreadable, CodeMismatch };
// Startup-owner only. Terminal results never invoke the probe again.
class StartupReadiness {
  public:
    enum class State { Waiting, Verified, UnsupportedConfiguration, TimedOut };
    static constexpr std::uint64_t TimeoutMs = 120000;
    static constexpr std::uint64_t RetryMs = 250;
    StartupReadiness(bool supported, std::uint64_t started) noexcept
        : state_(supported ? State::Waiting : State::UnsupportedConfiguration), started_(started) {}
    template <class Probe> State Poll(std::uint64_t now, Probe &&probe) noexcept {
        if (state_ != State::Waiting) return state_;
        const auto elapsed = now - started_;
        if (elapsed >= TimeoutMs) return state_ = State::TimedOut;
        if (attempted_ && elapsed - lastAttempt_ < RetryMs) return state_;
        attempted_ = true;
        lastAttempt_ = elapsed;
        evidence_ = probe();
        if (evidence_ == InstructionEvidence::Verified) state_ = State::Verified;
        return state_;
    }
    InstructionEvidence LastEvidence() const noexcept { return evidence_; }
  private:
    State state_;
    std::uint64_t started_, lastAttempt_{};
    bool attempted_{};
    InstructionEvidence evidence_{InstructionEvidence::Unreadable};
};
} // namespace scripthookv_ce::runtime::story3889
