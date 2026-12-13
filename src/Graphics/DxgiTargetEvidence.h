#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <span>
namespace scripthookv_ce::graphics {
// Diagnostic data only. No decoded address is ever a callable target.
enum class RelativeBranch {
    None,
    Jump32,
    Jump8,
    Call32,
    Conditional32,
    Conditional8
};
struct BranchEvidence {
    RelativeBranch kind{};
    unsigned length{};
    std::int32_t displacement{};
    std::uintptr_t destination{};
    bool valid{};
};
BranchEvidence DecodeRelativeBranch(std::uintptr_t entry, std::span<const unsigned char> bytes) noexcept;
// Recognizes only FF25 + zero RIP displacement + one inline 64-bit address.
// No memory access, recursive decoding or callable-target authorization.
bool DecodeInlineAbsoluteRelay(std::span<const unsigned char>, std::uintptr_t &target) noexcept;
struct DxgiTargetEvidence {
    bool bodyMismatch{};
    std::uintptr_t entry{};
    ULONGLONG tick{};
    std::array<unsigned char, 16> bytes{};
    unsigned size{};
    std::array<std::uint8_t, 32> observedHash{};
};
// Same exact-body predicate as acquisition. Evidence never grants permission.
bool DxgiPresentBodyMatches(std::uintptr_t entry, std::span<const unsigned char> body,
                            DxgiTargetEvidence *evidence) noexcept;
// At most one 14-byte private-relay snapshot; embedded target metadata only.
// No reads at that embedded target, execution, recursive jump chasing or hooks.
// Called only after terminal rejection, on the acquisition controller thread.
void LogRejectedDxgiPresent(const DxgiTargetEvidence &evidence) noexcept;
} // namespace scripthookv_ce::graphics
