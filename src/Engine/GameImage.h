#pragma once

#include "BytePattern.h"
#include <windows.h>
#include <cstring>
#include <vector>

namespace scripthookv_ce::game {

struct Section {
    std::uint32_t rva{}, size{}, flags{};
};

// A read-only snapshot: scans and decoders never walk live game memory.
struct Image {
    std::uintptr_t base{};
    std::vector<unsigned char> bytes;
    std::vector<Section> sections;

    bool Read(std::uintptr_t rva, void *out, std::size_t count) const noexcept {
        if (!out || rva > bytes.size() || count > bytes.size() - rva)
            return false;
        std::memcpy(out, bytes.data() + rva, count);
        return true;
    }

    bool In(std::uintptr_t rva, std::size_t count, std::uint32_t required, std::uint32_t forbidden = 0) const noexcept {
        for (const auto &section : sections) {
            if (rva >= section.rva && rva - section.rva <= section.size && count <= section.size - (rva - section.rva))
                return (section.flags & required) == required && !(section.flags & forbidden);
        }
        return false;
    }

    static bool Reader(void *raw, std::uintptr_t address, void *out, std::size_t count) {
        const auto &image = *static_cast<Image *>(raw);
        return address >= image.base && image.Read(address - image.base, out, count);
    }
};

using Pattern = engine::BytePattern;
inline std::optional<Pattern> Parse(std::string_view text) {
    return engine::ParseBytePattern(text);
}

inline std::vector<std::uintptr_t> Scan(const Image &image, const Pattern &pattern, std::uint32_t required,
                                        std::uint32_t forbidden = 0) {
    std::vector<std::uintptr_t> result;
    for (const auto &section : image.sections) {
        if ((section.flags & required) != required || (section.flags & forbidden) || section.rva > image.bytes.size() ||
            section.size > image.bytes.size() - section.rva)
            continue;
        bool limitReached = false;
        engine::VisitPatternMatches(std::span<const std::uint8_t>(image.bytes).subspan(section.rva, section.size),
                                    pattern, [&](std::size_t offset) {
                                        result.push_back(section.rva + offset);
                                        limitReached = result.size() > 4096;
                                        return !limitReached;
                                    });
        if (limitReached)
            break;
    }
    return result;
}

} // namespace scripthookv_ce::game
