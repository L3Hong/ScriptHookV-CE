#include "PatternScanner.h"
#include "BytePattern.h"
#include "../Runtime/PoolCodeLifetime.h"
#include <sstream>
#include <string>
#include <limits>
#include <array>
#include <algorithm>
#include <cstring>
namespace scripthookv_ce::engine {
Pattern ParsePattern(const char *text) {
    if (!text)
        throw std::invalid_argument("Null byte pattern");
    const auto parsed = ParseBytePattern(text);
    if (!parsed)
        throw std::invalid_argument("Malformed byte pattern");
    Pattern result;
    for (const int byte : *parsed) {
        result.bytes.push_back(static_cast<std::uint8_t>(byte < 0 ? 0 : byte));
        result.mask.push_back(byte >= 0);
    }
    return result;
}

std::vector<Match> ScanModule(HMODULE module, const Pattern &pattern, std::size_t maxMatches) {
    std::vector<Match> matches;
    if (!module || !maxMatches || pattern.bytes.empty() || pattern.bytes.size() != pattern.mask.size())
        return matches;

    // ReadProcessMemory contains invalid handles/headers rather than directly
    // dereferencing a potentially stale module or an unreadable code page.
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto read = [](std::uintptr_t address, void *out, std::size_t size) {
        SIZE_T done{};
        return address && size <= UINTPTR_MAX - address &&
               ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address), out, size, &done) &&
               done == size;
    };
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!read(base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
        dos.e_lfanew > 4096 || base > UINTPTR_MAX - static_cast<unsigned>(dos.e_lfanew))
        return matches;
    const auto ntAddress = base + dos.e_lfanew;
    if (!read(ntAddress, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64) || !nt.FileHeader.NumberOfSections ||
        nt.FileHeader.NumberOfSections > 96 || nt.OptionalHeader.SizeOfImage < sizeof nt ||
        base > UINTPTR_MAX - nt.OptionalHeader.SizeOfImage)
        return matches;

    const auto sectionRva = static_cast<std::size_t>(dos.e_lfanew) + 24 + nt.FileHeader.SizeOfOptionalHeader;
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    const auto sectionBytes = sections.size() * sizeof sections[0];
    if (sectionRva > nt.OptionalHeader.SizeOfImage || sectionBytes > nt.OptionalHeader.SizeOfImage - sectionRva ||
        !read(base + sectionRva, sections.data(), sectionBytes))
        return matches;

    BytePattern parsed;
    for (std::size_t index = 0; index < pattern.bytes.size(); ++index)
        parsed.push_back(pattern.mask[index] ? pattern.bytes[index] : -1);
    for (const auto &section : sections) {
        if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        const auto size = section.Misc.VirtualSize;
        if (section.VirtualAddress > nt.OptionalHeader.SizeOfImage ||
            size > nt.OptionalHeader.SizeOfImage - section.VirtualAddress || size < parsed.size())
            continue;
        std::vector<std::uint8_t> bytes(size);
        if (!read(base + section.VirtualAddress, bytes.data(), bytes.size()))
            continue;
        VisitPatternMatches(bytes, parsed, [&](std::size_t offset) {
            matches.push_back({base + section.VirtualAddress + offset});
            return matches.size() < maxMatches;
        });
        if (matches.size() >= maxMatches)
            break;
    }
    return matches;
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
