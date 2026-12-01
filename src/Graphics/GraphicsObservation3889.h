#pragma once
#include "../Engine/GameBuildProfile3889Graphics.h"
namespace scripthookv_ce::graphics {
// Caller-owned observations only. A match is NOT permission to dereference GTA,
// install a hook, acquire an unknown critical section or impersonate its TLS.
struct GraphicsObservation {
    std::array<std::uint8_t, 32> fingerprint{};
    std::uintptr_t imageBase{}, publishedToken{}, tlsToken{}, tlsContext{};
    std::uint32_t owner{}, current{}, depth{};
    bool teardown{}, deviceFailed{};
};
enum class ObservationStatus {
    Unsupported,
    Stopping,
    WrongOwner,
    WrongTls,
    MatchesEvidence
};
inline ObservationStatus Inspect(const GraphicsObservation &copy) noexcept {
    namespace profile = game::legacy3889;
    if (copy.fingerprint != profile::Fingerprint || !copy.imageBase ||
        copy.imageBase > UINTPTR_MAX - profile::ImageSize)
        return ObservationStatus::Unsupported;
    if (copy.teardown || copy.deviceFailed)
        return ObservationStatus::Stopping;
    if (!copy.owner || copy.owner != copy.current)
        return ObservationStatus::WrongOwner;
    if (!copy.publishedToken || copy.publishedToken != copy.tlsToken || !copy.depth || copy.depth > 0x7fffffffu ||
        copy.tlsContext != copy.imageBase + profile::graphics::ContextWrapper)
        return ObservationStatus::WrongTls;
    return ObservationStatus::MatchesEvidence;
}
} // namespace scripthookv_ce::graphics
