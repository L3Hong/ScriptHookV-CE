#include "Runtime/ShceAbiAdapter.h"

#include <fstream>
#include <iostream>
#include <set>
#include <string>

// Offline real-table qualification only. No native handlers or game code execute.
int main(int argc, char** argv) {
    using namespace scripthookv_ce::runtime::shce;
    if (argc != 5) return 2;
    const auto edition = std::string(argv[2]) == "legacy" ? Edition::Legacy : Edition::Enhanced;
    std::array<std::uint8_t, 32> sha{};
    if (!ShceRuntimeResolver::ParseSha256Hex(argv[3], sha)) return 3;
    const std::string path(argv[1]);
    ShceRuntimeResolver table;
    if (table.LoadFromFile(std::wstring(path.begin(), path.end()), edition, sha) != LoadError::Ok) return 4;
    std::ifstream demand(argv[4]);
    if (!demand) return 5;
    std::set<std::uint64_t> identities;
    unsigned siteCount = 0, rejected = 0, practical = 0;
    std::uint64_t hash = 0;
    unsigned args = 0, sites = 0;
    while (demand >> std::hex >> hash >> std::dec >> args >> sites) {
        identities.insert(hash);
        siteCount += sites;
        const auto resolved = table.Resolve(hash);
        const auto outcome = EvaluateHistoricalAbiContract(resolved.metadata, args);
        if (!resolved.PermitsExecution() || !outcome.Permitted()) {
            ++rejected;
            std::cerr << "REJECT " << std::hex << hash << std::dec << " args=" << args << '\n';
        }
        if (outcome.practicalCompatibilityDefaultUsed) {
            ++practical;
            if (hash != 0x49733E92263139D1ull || args != 1u ||
                resolved.targetHash != 0x1DE99C193C7EC64Bull || outcome.appendCount != 1u ||
                outcome.appendSlots[0] != 0x40A00000ull || outcome.provenContractId != nullptr)
                return 6;
        }
    }
    if (!demand.eof()) return 7;
    const bool passed = identities.size() == 111u && siteCount == 260u && rejected == 0u && practical == 1u;
    std::cout << "NATIVETRAINER_DIRECT_DEMAND identities=" << identities.size() << " sites=" << siteCount
              << " rejected=" << rejected << " practicalDefaults=" << practical
              << " indirectSitesExcluded=11 historicalEquivalenceProven=0 passed=" << passed << '\n';
    return passed ? 0 : 1;
}
