#include "NativeRuntime.h"
#include "StoryGate3889.h"
#include "NativeTranslationCache.h"
#include "HandlerResolutionWatch.h"
namespace scripthookv_ce::runtime {
void NativeRuntime::ConfigureTranslation(const scripthookv_ce::BuildInfo &build) noexcept {
    InvalidateNativeValidation();
    m_profile.store(story3889::ExactBuild(build) ? translation::Profile::Legacy3889
                                                 : translation::Profile::Unsupported);
    ++m_translationEpoch;
}
translation::Result NativeRuntime::Translate(std::uint64_t hash) const noexcept {

    thread_local NativeTranslationCache<> cache;
    bool hit{};
    const auto result = cache.Get(hash, m_profile.load(), m_translationEpoch.load(), translation::Translate, &hit);
    return result;
}
} // namespace scripthookv_ce::runtime
namespace scripthookv_ce::runtime {
NativeRuntime &NativeRuntime::Instance() {
    static NativeRuntime n;
    return n;
}
void NativeRuntime::SetResolver(NativeHandler (*r)(std::uint64_t)) {
    m_resolver.store(r, std::memory_order_release);
    m_resolverGeneration.fetch_add(1, std::memory_order_acq_rel);
    InvalidateNativeValidation();
}
NativeHandler NativeRuntime::Resolve(std::uint64_t hash) const noexcept {
    const auto generation = m_resolverGeneration.load(std::memory_order_acquire);
    const auto resolver = m_resolver.load(std::memory_order_acquire);
    const auto handler = resolver ? resolver(hash) : nullptr;
    if (generation != m_resolverGeneration.load(std::memory_order_acquire))
        return nullptr;
    thread_local HandlerResolutionWatch<> watch;
    if (watch.Changed(hash, reinterpret_cast<std::uintptr_t>(handler), generation))
        InvalidateNativeValidation();
    return handler;
}
} // namespace scripthookv_ce::runtime
