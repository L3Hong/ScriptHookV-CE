#pragma once
#include <cstdint>
#include <atomic>
#include "NativeTranslation.h"
#include "ShceRuntimeResolver.h"
#include "ProductionNativeGate.h"
#include "NativeValidationEpoch.h"
#include "ImmutableHandlerTable.h"
#include <memory>
#include <vector>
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
    shce::LoadError ConfigureShceBuffer(std::span<const std::uint8_t> buffer, shce::Edition edition,
                                        std::span<const std::uint8_t, 32> exeSha256) noexcept;
    shce::LoadError ConfigureShceFile(const std::wstring &path, shce::Edition edition,
                                      std::span<const std::uint8_t, 32> exeSha256) noexcept;
    void ShutdownShce() noexcept;
    bool IsShceActive() const noexcept {
        return m_activeShce.load(std::memory_order_acquire) != nullptr;
    }
    const shce::ShceRuntimeResolver &ShceResolver() const noexcept {
        const auto *snapshot = m_activeShce.load(std::memory_order_acquire);
        return snapshot ? *snapshot : m_emptyShce;
    }
    shce::ResolveResult TranslateShce(std::uint64_t hash) const noexcept {
        const auto *snapshot = m_activeShce.load(std::memory_order_acquire);
        return snapshot ? snapshot->Resolve(hash) : shce::ResolveResult{};
    }
    translation::Result Translate(std::uint64_t hash) const noexcept;
    translation::Profile TranslationProfile() const noexcept {
        return m_profile.load();
    }
    static constexpr bool InvocationAllowed() noexcept {
        return false; // Live invocation needs a separately reviewed validation gate.
    }

  private:
    std::atomic<translation::Profile> m_profile{translation::Profile::Unsupported};
    std::atomic<std::uint64_t> m_resolverGeneration{};
    shce::ShceRuntimeResolver m_emptyShce;
    std::atomic<const shce::ShceRuntimeResolver *> m_activeShce{};
    std::vector<std::unique_ptr<const shce::ShceRuntimeResolver>> m_shceLifetimes;
    ProductionNativeGate m_production;
    using HandlerTable = ImmutableHandlerTable<NativeHandler>;
    std::atomic<const HandlerTable *> m_handlers{};
    // Published snapshots remain alive through callbacks fetched before a
    // lifecycle transition; reclamation is process teardown, never a tick.
    std::vector<std::unique_ptr<const HandlerTable>> m_handlerLifetimes;
    std::atomic<NativeHandler (*)(std::uint64_t)> m_resolver{};
};
} // namespace scripthookv_ce::runtime
