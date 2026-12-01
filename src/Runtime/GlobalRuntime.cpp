#include "GlobalRuntime.h"
#include "BuildBackend.h"
#include "scripthookv_ce/runtime.h"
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
    const auto *backend = FindBuildBackend(Build());
    return backend ? backend->resolveGlobal(i) : nullptr;
}
} // namespace scripthookv_ce::runtime
