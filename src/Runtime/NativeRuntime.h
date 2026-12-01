#pragma once
#include <cstdint>
#include <atomic>
#include "NativeTranslation.h"
#include "ProductionNativeGate.h"
#include "NativeValidationEpoch.h"
namespace scripthookv_ce {
struct BuildInfo;
}
namespace scripthookv_ce::runtime {
bool ConfigureRegistration3889(const scripthookv_ce::BuildInfo &) noexcept;
using NativeHandler = void (*)(void *);
class NativeRuntime {
  public:
    static NativeRuntime &Instance();
    void SetResolver(NativeHandler (*)(std::uint64_t));
    NativeHandler Resolve(std::uint64_t) const noexcept;
    std::uint64_t ResolverGeneration() const noexcept {
        return m_resolverGeneration.load(std::memory_order_acquire);
    }
    ProductionNativeGate &Production() noexcept {
        return m_production;
    }
    void ConfigureTranslation(const scripthookv_ce::BuildInfo &) noexcept;
    translation::Result Translate(std::uint64_t hash) const noexcept;
    translation::Profile TranslationProfile() const noexcept {
        return m_profile.load();
    }
    static constexpr bool InvocationAllowed() noexcept {
        return false; // Live invocation needs a separately reviewed validation gate.
    }

  private:
    std::atomic<translation::Profile> m_profile{translation::Profile::Unsupported};
    std::atomic<std::uint64_t> m_translationEpoch{}, m_resolverGeneration{};
    ProductionNativeGate m_production;
    std::atomic<NativeHandler (*)(std::uint64_t)> m_resolver{};
};
} // namespace scripthookv_ce::runtime
