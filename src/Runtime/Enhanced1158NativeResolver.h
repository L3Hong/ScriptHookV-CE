#pragma once

#include "../Engine/GameImage.h"
#include "NativeTranslation.h"
#include "scripthookv_ce/common.h"
#include <array>
#include <optional>

namespace scripthookv_ce::runtime {
// Hash/handler lookup only. Construction never publishes a game context,
// installs hooks, admits plugins, or grants permission to invoke a handler.
class Enhanced1158NativeResolver {
  public:
    struct Reader {
        bool (*read)(void *, std::uintptr_t, void *, std::size_t){};
        void *context{};
    };
    enum class Status {
        Resolved,
        InvalidHash,
        NotRegistered,
        MalformedTable,
        InvalidHandler
    };
    struct Result {
        std::uintptr_t handler{};
        std::uint64_t translatedHash{};
        unsigned nodesVisited{};
        Status status{Status::InvalidHash};
    };

    static std::optional<Enhanced1158NativeResolver> Create(const game::Image &, const BuildInfo &) noexcept;
    Result Resolve(const Reader &, std::uint64_t incomingHash) const noexcept;
    // NativeRuntime has already translated the SDK input before invoking its resolver.
    Result Lookup(const Reader &, std::uint64_t currentHash) const noexcept;

  private:
    struct Range {
        std::uintptr_t rva{}, size{};
    };
    bool ContainsCode(std::uintptr_t) const noexcept;
    std::uintptr_t base_{}, table_{};
    std::array<Range, 96> code_{};
    std::size_t codeCount_{};
};
} // namespace scripthookv_ce::runtime
