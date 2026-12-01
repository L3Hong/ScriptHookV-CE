#include "PatternScanner.h"
#include "../Runtime/PoolCodeLifetime.h"
#include <sstream>
#include <string>
#include <limits>
#include <array>
#include <algorithm>
#include <cstring>
namespace scripthookv_ce::engine {
Pattern ParsePattern(const char *text) {
    Pattern p;
    std::istringstream in(text);
    std::string t;
    while (in >> t) {
        if (t == "?" || t == "??") {
            p.bytes.push_back(0);
            p.mask.push_back(false);
        } else {
            p.bytes.push_back((std::uint8_t)std::stoul(t, nullptr, 16));
            p.mask.push_back(true);
        }
    }
    return p;
}
std::vector<Match> ScanModule(HMODULE module, const Pattern &p, std::size_t maxMatches) {
    std::vector<Match> out;
    if (!module || p.bytes.empty() || p.bytes.size() != p.mask.size())
        return out;
    auto *base = (std::uint8_t *)module;
    auto *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return out;
    auto *nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return out;
    for (auto &s : std::span<IMAGE_SECTION_HEADER>(
             (IMAGE_SECTION_HEADER *)((std::uint8_t *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader),
             nt->FileHeader.NumberOfSections)) {
        if (!(s.Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        auto *start = base + s.VirtualAddress;
        std::size_t size = s.Misc.VirtualSize;
        if (size < p.bytes.size())
            continue;
        for (std::size_t i = 0; i <= size - p.bytes.size(); ++i) {
            bool ok = true;
            for (std::size_t j = 0; j < p.bytes.size(); ++j)
                if (p.mask[j] && start[i + j] != p.bytes[j]) {
                    ok = false;
                    break;
                }
            if (ok) {
                out.push_back({(uintptr_t)(start + i)});
                if (out.size() >= maxMatches)
                    return out;
            }
        }
    }
    return out;
}
std::optional<std::uintptr_t> ResolveRipRelative(std::uintptr_t instruction, std::size_t displacementOffset,
                                                 std::size_t instructionLength) {
    if (!instruction || displacementOffset > PTRDIFF_MAX || instructionLength > PTRDIFF_MAX)
        return std::nullopt;
    auto field = Address(instruction).add(static_cast<std::ptrdiff_t>(displacementOffset));
    std::int32_t displacement{};
    SIZE_T bytes{};
    if (!field ||
        !ReadProcessMemory(GetCurrentProcess(), field.as<void *>(), &displacement, sizeof displacement, &bytes) ||
        bytes != sizeof displacement)
        return std::nullopt;
    auto target = Address(instruction).add(static_cast<std::ptrdiff_t>(instructionLength)).add(displacement);
    return target ? std::optional(target.value()) : std::nullopt;
}
Address Address::add(std::ptrdiff_t offset) const noexcept {
    if (!m_value)
        return {};
    if (offset >= 0) {
        if (static_cast<std::uintptr_t>(offset) > UINTPTR_MAX - m_value)
            return {};
        return Address(m_value + offset);
    }
    const auto magnitude = static_cast<std::uintptr_t>(-(offset + 1)) + 1;
    return magnitude < m_value ? Address(m_value - magnitude) : Address{};
}
Address Address::rip(std::size_t displacementSize) const noexcept {
    if (displacementSize != 4)
        return {};
    auto resolved = ResolveRipRelative(m_value, 0, 4);
    return Address(resolved.value_or(0));
}
bool Address::nop(std::span<const std::uint8_t> expected) const noexcept {
    if (!m_value || expected.empty() || expected.size() > 4096 || expected.size() > UINTPTR_MAX - m_value)
        return false;
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(as<void *>(), &region, sizeof region) || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto offset = m_value - reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    if (offset > region.RegionSize || expected.size() > region.RegionSize - offset)
        return false;
    std::array<std::uint8_t, 4096> original{};
    SIZE_T bytes{};
    if (!ReadProcessMemory(GetCurrentProcess(), as<void *>(), original.data(), expected.size(), &bytes) ||
        bytes != expected.size())
        return false;
    if (!std::equal(expected.begin(), expected.end(), original.begin()))
        return false;
    DWORD previous{};
    // Fail fast rather than modifying code during a pool execution lease.
    runtime::PoolCodeWriteLease codeWrite;
    if (!codeWrite)
        return false;
    if (!VirtualProtect(as<void *>(), expected.size(), PAGE_EXECUTE_READWRITE, &previous))
        return false;
    std::memset(as<void *>(), 0x90, expected.size());
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), as<void *>(), expected.size()) != FALSE;
    DWORD ignored{};
    return VirtualProtect(as<void *>(), expected.size(), previous, &ignored) != FALSE && flushed;
}
Address ScanUnique(HMODULE module, const char *pattern) {
    auto matches = ScanModule(module, ParsePattern(pattern), 2);
    return Address(matches.size() == 1 ? matches.front().address : 0);
}
namespace literals {
Address operator""_Scan(const char *pattern, std::size_t length) {
    const std::string text(pattern, length);
    return ScanUnique(GetModuleHandleW(nullptr), text.c_str());
}
} // namespace literals
bool IsExecutableAddress(std::uintptr_t address) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery((void *)address, &mbi, sizeof(mbi)))
        return false;
    return mbi.State == MEM_COMMIT &&
           (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
} // namespace scripthookv_ce::engine
