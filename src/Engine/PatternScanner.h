#pragma once
#include <windows.h>
#include <span>
#include <vector>
#include <optional>
#include <cstdint>
#include <type_traits>
#include <stdexcept>
#include <string>
namespace scripthookv_ce::engine {
struct Pattern {
    std::vector<std::uint8_t> bytes;
    std::vector<bool> mask;
};
struct Match {
    std::uintptr_t address{};
};
Pattern ParsePattern(const char *text);
std::vector<Match> ScanModule(HMODULE module, const Pattern &pattern, std::size_t maxMatches = 64);
std::optional<std::uintptr_t> ResolveRipRelative(std::uintptr_t instruction, std::size_t displacementOffset,
                                                 std::size_t instructionLength);
bool IsExecutableAddress(std::uintptr_t address);
class Address {
  public:
    Address() noexcept = default;
    explicit Address(std::uintptr_t value) noexcept : m_value(value) {}
    explicit operator bool() const noexcept {
        return m_value != 0;
    }
    std::uintptr_t value() const noexcept {
        return m_value;
    }
    Address add(std::ptrdiff_t offset) const noexcept;
    // Displacement is at this address; relative base follows its signed dword.
    Address rip(std::size_t displacementSize = 4) const noexcept;
    template <class T> T as() const {
        static_assert(std::is_pointer_v<T> || std::is_reference_v<T> || std::is_integral_v<T>);
        if constexpr (std::is_reference_v<T>) {
            if (!m_value)
                throw std::runtime_error("Cannot bind a reference to an unresolved scan");
            return *reinterpret_cast<std::remove_reference_t<T> *>(m_value);
        } else if constexpr (std::is_pointer_v<T>)
            return reinterpret_cast<T>(m_value);
        else
            return static_cast<T>(m_value);
    }
    // Explicit patching only; require the exact expected bytes to prevent
    // patching a stale or incorrectly resolved address.
    bool nop(std::span<const std::uint8_t> expected) const noexcept;

  private:
    std::uintptr_t m_value{};
};
Address ScanUnique(HMODULE module, const char *pattern);
namespace literals {
// Performs a unique scan of the main module. Import this namespace explicitly.
Address operator""_Scan(const char *pattern, std::size_t length);
} // namespace literals
} // namespace scripthookv_ce::engine
