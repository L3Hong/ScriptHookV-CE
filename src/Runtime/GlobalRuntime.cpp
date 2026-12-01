#include "GlobalRuntime.h"
#include "GlobalAddress.h"
#include "../Engine/GameBuildContextWin.h"
namespace scripthookv_ce::runtime {
GlobalRuntime &GlobalRuntime::Instance() {
    static GlobalRuntime g;
    return g;
}
void GlobalRuntime::SetResolver(std::uint64_t *(*r)(std::int32_t)) {
    m_resolver.store(r);
}
std::uint64_t *GlobalRuntime::Resolve(std::int32_t i) const noexcept {
    if (const auto resolver = m_resolver.load())
        return resolver(i);
    const auto *game = scripthookv_ce::game::GetGameBuildContext();
    if (!game || game->build != scripthookv_ce::game::legacy3889::Build)
        return nullptr;
    return reinterpret_cast<std::uint64_t *>(GlobalAddress(game->globals, i, [](auto address, void *out, auto size) {
        return scripthookv_ce::game::LocalRead(nullptr, address, out, size);
    }));
}
} // namespace scripthookv_ce::runtime
