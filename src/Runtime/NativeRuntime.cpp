#include "NativeRuntime.h"
#include "../Engine/BuildCatalog.h"
namespace scripthookv_ce::runtime {
void NativeRuntime::ConfigureTranslation(const scripthookv_ce::BuildInfo &build) noexcept {
    InvalidateNativeValidation();
    const auto *profile = game::FindBuildProfile(build);
    m_profile.store(profile ? profile->translation : translation::Profile::Unsupported);
}
shce::LoadError NativeRuntime::ConfigureShceBuffer(std::span<const std::uint8_t> buffer, shce::Edition edition,
                                                   std::span<const std::uint8_t, 32> exeSha256) noexcept {
    m_handlers.store(nullptr, std::memory_order_release);
    m_activeShce.store(nullptr, std::memory_order_release);
    ++m_resolverGeneration;
    InvalidateNativeValidation();
    try {
        auto snapshot = std::make_unique<shce::ShceRuntimeResolver>();
        const auto error = snapshot->LoadFromBuffer(buffer, edition, exeSha256, shce::LookupStrategy::ImmutableHashTable);
        if (error != shce::LoadError::Ok) return error;
        const auto *published = snapshot.get();
        m_shceLifetimes.push_back(std::move(snapshot));
        m_activeShce.store(published, std::memory_order_release);
        if (const auto resolver = m_resolver.load(std::memory_order_acquire)) SetResolver(resolver);
        return shce::LoadError::Ok;
    } catch (...) { return shce::LoadError::NotProductionQualified; }

}
shce::LoadError NativeRuntime::ConfigureShceFile(const std::wstring &path, shce::Edition edition,
                                                 std::span<const std::uint8_t, 32> exeSha256) noexcept {
    m_handlers.store(nullptr, std::memory_order_release);
    m_activeShce.store(nullptr, std::memory_order_release);
    ++m_resolverGeneration;
    InvalidateNativeValidation();
    try {
        auto snapshot = std::make_unique<shce::ShceRuntimeResolver>();
        const auto error = snapshot->LoadFromFile(path, edition, exeSha256, shce::LookupStrategy::ImmutableHashTable);
        if (error != shce::LoadError::Ok) return error;
        const auto *published = snapshot.get();
        m_shceLifetimes.push_back(std::move(snapshot));
        m_activeShce.store(published, std::memory_order_release);
        if (const auto resolver = m_resolver.load(std::memory_order_acquire)) SetResolver(resolver);
        return shce::LoadError::Ok;
    } catch (...) { return shce::LoadError::NotProductionQualified; }

}
void NativeRuntime::ShutdownShce() noexcept {
    m_handlers.store(nullptr, std::memory_order_release);
    m_activeShce.store(nullptr, std::memory_order_release);
    ++m_resolverGeneration;
    InvalidateNativeValidation();
    // Do not clear storage borrowed by an already-fetched callback. Immutable
    // retired generations remain resident with this pinned runtime until exit.

}
translation::Result NativeRuntime::Translate(std::uint64_t hash) const noexcept {
    const auto result = TranslateShce(hash);
    return {result.targetHash, result.status};

}
} // namespace scripthookv_ce::runtime
namespace scripthookv_ce::runtime {
NativeRuntime &NativeRuntime::Instance() {
    alignas(NativeRuntime) static unsigned char storage[sizeof(NativeRuntime)];
    static auto *const runtime = ::new (storage) NativeRuntime;
    return *runtime; // Pinned ASIs can call back after CRT atexit at process detach.
}
void NativeRuntime::SetResolver(NativeHandler (*r)(std::uint64_t)) {
    m_handlers.store(nullptr, std::memory_order_release);
    m_resolver.store(r, std::memory_order_release);
    m_resolverGeneration.fetch_add(1, std::memory_order_acq_rel);
    InvalidateNativeValidation();
    const auto generation = m_resolverGeneration.load(std::memory_order_acquire);
    const auto *shce = m_activeShce.load(std::memory_order_acquire);
    if (!r || !shce) return;
    try {
        auto table = std::make_unique<HandlerTable>();
        table->Build(shce->Records(), r);
        const auto *published = table.get();
        m_handlerLifetimes.push_back(std::move(table));
        if (generation == m_resolverGeneration.load(std::memory_order_acquire) &&
            shce == m_activeShce.load(std::memory_order_acquire))
            m_handlers.store(published, std::memory_order_release);
    } catch (...) {
        m_production.Close(); // Never fall back to live registration polling.
    }
}
NativeHandler NativeRuntime::Resolve(std::uint64_t hash) const noexcept {
    const auto *table = m_handlers.load(std::memory_order_acquire);
    return table ? table->Find(hash) : nullptr;
}
} // namespace scripthookv_ce::runtime
