#pragma once

#include "GameImage.h"
#include "BuildProfile.h"
#include <sstream>

namespace scripthookv_ce::game {

struct SignatureAudit {
    struct Entry {
        SignatureId id;
        std::optional<std::uintptr_t> address;
    };
    std::vector<Entry> entries;
    std::vector<std::string> diagnostics;

    std::optional<std::uintptr_t> Get(SignatureId id) const {
        for (const auto &entry : entries)
            if (entry.id == id)
                return entry.address;
        return {};
    }
    bool Passed() const noexcept {
        if (entries.empty())
            return false;
        for (const auto &entry : entries)
            if (!entry.address)
                return false;
        return true;
    }
};

// Always report every signature, including when a prior signature fails.
// This checks anchors only. Build identity, instruction semantics, exact bytes,
// pages and live execution context are independently validated by the resolver.
inline SignatureAudit AuditSignatures(const Image &image, std::span<const GameSignature> signatures) {
    SignatureAudit audit;
    for (const auto &signature : signatures) {
        bool duplicate{};
        for (const auto &entry : audit.entries)
            duplicate |= entry.id == signature.id;
        audit.entries.push_back({signature.id, {}});
        if (duplicate) {
            audit.diagnostics.push_back(std::string(signature.name) + ".Rejected duplicate signature identifier");
            continue;
        }
        const auto pattern = Parse(signature.pattern);
        if (!pattern) {
            audit.diagnostics.push_back(std::string(signature.name) + ".Rejected malformed signature");
            continue;
        }
        const auto matches = Scan(image, *pattern, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ);
        std::ostringstream line;
        line << signature.name << " matches=" << matches.size() << " expectedRva=0x" << std::hex
             << signature.expectedRva;
        std::size_t anchors{};
        for (const auto match : matches)
            if (match == signature.expectedRva)
                ++anchors;
        if (matches.size() > 4096)
            line << " rejected=match_limit";
        else if (anchors != 1)
            line << " rejected=reference_anchor_missing";
        else {
            audit.entries.back().address = signature.expectedRva;
            line << (matches.size() == 1 ? " selected=unique" : " selected=verified_reference_path");
        }
        if (!audit.Get(signature.id) && !matches.empty()) {
            line << " candidateRvas=";
            for (std::size_t index = 0; index < matches.size() && index < 8; ++index)
                line << (index ? ",0x" : "0x") << matches[index];
            if (matches.size() > 8)
                line << ",...";
        }
        audit.diagnostics.push_back(line.str());
    }
    return audit;
}

} // namespace scripthookv_ce::game
