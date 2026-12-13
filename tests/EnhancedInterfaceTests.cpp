#include "Engine/Enhanced1158GraphicsProfile.h"
#include <iostream>
#include <stdexcept>
using namespace scripthookv_ce::game::enhanced1158::presentation;
namespace {
unsigned checks{};
void Check(bool value) {
    ++checks;
    if (!value)
        throw std::runtime_error("Interface admission regression");
}
template <std::size_t N> auto Absolute(const InterfaceProfile<N> &profile, std::uintptr_t base) {
    auto result = profile.methods;
    for (auto &value : result)
        value += base;
    return result;
}
template <std::size_t N> void RejectMutations(const InterfaceProfile<N> &profile) {
    for (const std::uintptr_t base : {std::uintptr_t{0x180000000}, std::uintptr_t{0x7ff9703e0000}}) {
        const auto table = base + profile.tableRva;
        auto methods = Absolute(profile, base);
        Check(InterfaceMatches(profile, base, profile.imageSize, table, methods));
        Check(!InterfaceMatches(profile, base, profile.imageSize + 0x1000, table, methods));
        Check(!InterfaceMatches(profile, base, profile.imageSize, table + 8, methods));
        Check(!InterfaceMatches(profile, 0, profile.imageSize, table, methods));
        Check(!InterfaceMatches(profile, UINTPTR_MAX - 1, profile.imageSize, table, methods));
        for (std::size_t slot = 0; slot < N; ++slot) {
            methods[slot] += 1;
            Check(!InterfaceMatches(profile, base, profile.imageSize, table, methods));
            methods[slot] -= 1;
        }
    }
}
} // namespace
int main() {
    try {
        // These constants are independent fixtures from the frozen profile and
        // the captured/disk-verified system table, including Execute slot 10.
        const InterfaceProfile<19> captured{0x34f000, 0x249ab8,
            {0x65db0, 0x618c0, 0x60470, 0x89d90, 0xe1860, 0xeb490, 0xa0860,
             0xa2560, 0x2c8c0, 0x10b6c0, 0x39820, 0x10c3e0, 0x10b5a0,
             0x10b980, 0x14430, 0x6bda0, 0x647a0, 0x6dff0, 0x6e800}};
        constexpr std::uintptr_t base = 0x7ff9703e0000;
        const auto actual = Absolute(captured, base);
        Check(!InterfaceMatches(QueueProfiles[0], base, captured.imageSize, base + captured.tableRva, actual));
        Check(InterfaceMatches(QueueProfiles[1], base, captured.imageSize, base + captured.tableRva, actual));
        Check(QueueProfiles[0].imageSize == 0x351000 && QueueProfiles[0].tableRva == 0x24bab8 &&
              QueueProfiles[0].methods == QueueMethods && QueueMethods[10] == 0x3f890);
        for (const auto &profile : QueueProfiles) {
            RejectMutations(profile);
            // An otherwise matching new-size table with old method layout
            // must not be admitted by either profile.
            Check(!InterfaceMatches(profile, base, captured.imageSize, base + captured.tableRva,
                                    Absolute(QueueProfiles[0], base)));
        }
        RejectMutations(ChainProfile);
        auto invalid = captured;
        invalid.methods[10] = invalid.imageSize;
        Check(!InterfaceMatches(invalid, base, invalid.imageSize, base + invalid.tableRva, Absolute(invalid, base)));
        std::cout << checks << " exact interface acceptance/refusal checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
