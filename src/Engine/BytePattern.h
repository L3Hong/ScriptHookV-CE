#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace scripthookv_ce::engine {

// -1 is a whole-byte wildcard. Reject partial hex tokens and truncated bytes.
using BytePattern = std::vector<int>;

inline std::optional<BytePattern> ParseBytePattern(std::string_view text) {
    BytePattern result;
    std::istringstream stream{std::string(text)};
    std::string token;
    while (stream >> token) {
        if (token == "?" || token == "??") {
            result.push_back(-1);
            continue;
        }
        unsigned value{};
        const auto parsed = std::from_chars(token.data(), token.data() + token.size(), value, 16);
        if (token.size() != 2 || parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() || value > 255)
            return std::nullopt;
        result.push_back(static_cast<int>(value));
    }
    if (result.empty())
        return std::nullopt;
    return result;
}

// Visit offsets without allocating a second match list. Returning false stops
// scanning, so callers can enforce their own uniqueness or diagnostic limit.
template <class Visitor>
void VisitPatternMatches(std::span<const std::uint8_t> bytes, const BytePattern &pattern, Visitor &&visit) {
    if (pattern.empty() || pattern.size() > bytes.size())
        return;
    for (std::size_t offset = 0; offset <= bytes.size() - pattern.size(); ++offset) {
        bool matches = true;
        for (std::size_t index = 0; index < pattern.size(); ++index) {
            if (pattern[index] >= 0 && bytes[offset + index] != pattern[index]) {
                matches = false;
                break;
            }
        }
        if (matches && !visit(offset))
            return;
    }
}

} // namespace scripthookv_ce::engine
