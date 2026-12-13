#pragma once

#include "ShceRuntimeResolver.h"

#include <cstdint>

namespace scripthookv_ce::runtime::shce {

/// Explicit versioned historical ABI compatibility contracts (RC3 + RC4).
/// Policy:
/// - NEVER fabricate, guess, or infer defaults from script call frequency.
/// - NEVER copy Alexander Blade argument-adjustment tables.
/// - Every backward-compatible historical ABI transformation below is keyed strictly by
///   (historicalInputHash, verifiedModernTargetHash, exactCallerArgCount, exactTargetArgCount)
///   and backed by independent GTA V Legacy 1.0.3889.0 / Enhanced 1.0.1158.16 handler
///   machine-code disassembly proving the appended slot preserves original caller semantics.
/// - All unverified or out-of-contract argument counts remain deterministically fail-closed.
/// - The separately labelled RC4 practical ground-placement default is an explicit
///   compatibility policy; its historical equivalence is NOT proven.
/// - Direct modern SDK callers (@141-@143 shceModernNative*V1) NEVER use historical adapters.
enum class AbiAdaptationDecision : std::uint8_t {
    DirectExactMatch = 0,
    StrictModernCallerAllowed = 1,
    RejectedMissingModernSlots = 2,
    RejectedOverflowArgs = 3,
    RejectedUnverifiedAbiShift = 4,
    ProvenHistoricalAbiAdapted = 5,
    AuthorisedCompatibilityDefaultAdapted = 6
};

struct ProvenHistoricalAbiContract {
    std::uint64_t historicalInputHash{};
    std::uint64_t verifiedModernTargetHash{};
    std::uint8_t callerArgCount{};
    std::uint8_t targetArgCount{};
    std::uint8_t appendCount{};
    std::uint64_t appendSlots[2]{};
    const char* contractId{};
};

inline constexpr ProvenHistoricalAbiContract kProvenHistoricalAbiContracts[] = {
    // 1. END_TEXT_COMMAND_DISPLAY_TEXT (2 -> 3):
    //    Legacy 3889 cmd=0xa523c8 stores arg2 into CTextLayout+0x24 (0x1ddc6ac) and explicitly
    //    resets [0x1ddc6ac] to 0 at 0xa524d4 after every submission. Appending 0 preserves 2-arg layout.
    {0xCD015E5BB0D96A57ull, 0x25DD447A6EB3A86Full, 2u, 3u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-END_TEXT_COMMAND_DISPLAY_TEXT-2TO3"},

    // 2. DRAW_RECT (8 -> 9):
    //    Legacy 3889 cmd=0xa870a4 tests byte [rsp+0xc0] (arg8) at 0xa87140: 0 selects standard 2D HUD
    //    render flag 0x81, non-zero selects alternate stereo flag 0x82. Appending 0 preserves 8-arg HUD rect.
    {0x3A618A217E5154F0ull, 0x81645EE95A114FAEull, 8u, 9u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-DRAW_RECT-8TO9"},

    // 3. CREATE_VEHICLE (7 -> 8):
    //    Legacy 3889 cmd=0xd83b78 -> callee 0xf367ec checks byte [rbp+0x7f] (arg7) at 0xf36925 & 0xf36b1f:
    //    when 0, preserves original z <= -100.0f ground-Z lookup; non-zero opts out. Appending 0 preserves 7-arg ABI.
    {0xAF35D0D2583051B0ull, 0x5779387E956077A6ull, 7u, 8u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-CREATE_VEHICLE-7TO8"},

    // 4a. GET_GROUND_Z_FOR_3D_COORD (4 -> 6):
    //     Legacy 3889 cmd=0x3442772 tests arg4 (sil) at 0x36a586f and nested arg5 (dil) at 0x33ebd05:
    //     when arg4==0, skips the added water-level branch completely. Appending (0, 0) preserves 4-arg ABI.
    {0xC906A7DAB05C8D2Bull, 0xB1EAADCB692D69CEull, 4u, 6u, 2u, {0ull, 0ull},
     "RC3-ABI-V1-GET_GROUND_Z_FOR_3D_COORD-4TO6"},

    // 4b. GET_GROUND_Z_FOR_3D_COORD (5 -> 6):
    //     Preserves 5-arg caller's arg4 (water flag) and appends arg5=0 (dil==0 takes default water branch 0xd3c018).
    {0xC906A7DAB05C8D2Bull, 0xB1EAADCB692D69CEull, 5u, 6u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-GET_GROUND_Z_FOR_3D_COORD-5TO6"},

    // 5. IS_ENTITY_DEAD (1 -> 2):
    //    Legacy 3889 cmd=0x3d3adfb -> 0xa901aa: arg1 (bl) is unread on ped branch and skips the added
    //    [rax+0x188]&0x100 vehicle override check at 0x34eb5de when 0. Appending 0 preserves 1-arg ABI.
    {0x5F9532F3B5CC2551ull, 0x1C2F771CDC87A3A5ull, 1u, 2u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-IS_ENTITY_DEAD-1TO2"},

    // 6. SET_ENTITY_INVINCIBLE (2 -> 3):
    //    Legacy 3889 cmd=0x3ab5073: arg1 controls [entity+0x188] bit 8; arg2 is OR'd into [entity+0x190]
    //    (|= arg2 & 1). When arg2==0, OR-with-0 is a strict no-op preserving 2-arg ABI.
    {0x3882114BDE571AD4ull, 0x935364B4448CD584ull, 2u, 3u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-SET_ENTITY_INVINCIBLE-2TO3"},

    // 7. SET_ENTITY_HEALTH (2 -> 4):
    //    Legacy 3889 cmd=0xa9852f: arg2==0 sets instigator=nullptr (0x34579b6); arg3==0 triggers engine
    //    default damage hash fallback via cmove (0x3bc0696). Appending (0, 0) preserves 2-arg ABI.
    {0x6B76DC1F3AE6E6A3ull, 0xD25E9BDC14A0B649ull, 2u, 4u, 2u, {0ull, 0ull},
     "RC3-ABI-V1-SET_ENTITY_HEALTH-2TO4"},

    // 8. SPECIAL_ABILITY_FILL_METER (2 -> 3):
    //    Legacy 3889 cmd=0xd13f33/0x7ace00: arg2 selects CPlayerInfo::m_specialAbility[slot] ([rcx+slot*8+0x1370]).
    //    Slot 0 is the sole original single-slot special ability. Appending 0 preserves 2-arg ABI.
    {0x3DACA8DDC6FD4980ull, 0x15263A2A8A135DF3ull, 2u, 3u, 1u, {0ull, 0ull},
     "RC3-ABI-V1-SPECIAL_ABILITY_FILL_METER-2TO3"},

    // 9. SET_PED_AMMO (3 -> 4) [RC4]:
    //     Legacy 3889 0xd7c73c->0xd9cd8c and Enhanced 1158.16 0x2285f00->0x2281ea0 unpack arg3 into r9b
    //     and immediately discard r9b without saving or reading it (GetPedFromHandle 0x2bc134 takes ecx only;
    //     network branch explicitly zeroes r9d before call). Appending 0 preserves exact 3-arg semantics.
    {0x14E56BC5B5DB6A19ull, 0x45FC566246B3511Bull, 3u, 4u, 1u, {0ull, 0ull},
     "RC4-ABI-V1-SET_PED_AMMO-3TO4"},
};

[[nodiscard]] constexpr const ProvenHistoricalAbiContract* FindProvenHistoricalAbiContract(
    const Record& rec,
    std::uint32_t callerArgCount) noexcept {
    if (rec.inputHash == rec.targetHash)
        return nullptr; // Never adapt direct modern hashes; only verified historical aliases
    for (const auto& c : kProvenHistoricalAbiContracts) {
        if (rec.inputHash == c.historicalInputHash &&
            rec.targetHash == c.verifiedModernTargetHash &&
            rec.minArgs == c.targetArgCount &&
            rec.maxArgs == c.targetArgCount &&
            callerArgCount == c.callerArgCount &&
            static_cast<std::uint32_t>(c.callerArgCount) + c.appendCount == c.targetArgCount) {
            return &c;
        }
    }
    return nullptr;
}

struct AbiAdaptationOutcome {
    AbiAdaptationDecision decision{AbiAdaptationDecision::RejectedUnverifiedAbiShift};
    std::uint8_t requiredMinArgs{kUnobservedCount};
    std::uint8_t requiredMaxArgs{kUnobservedCount};
    std::uint32_t suppliedArgs{};
    bool fabricatedDefaultsUsed{false};
    std::uint8_t appendCount{};
    std::uint64_t appendSlots[2]{};
    const char* provenContractId{nullptr};
    const char* compatibilityDefaultId{nullptr};
    bool practicalCompatibilityDefaultUsed{false};

    [[nodiscard]] constexpr bool Permitted() const noexcept {
        return decision == AbiAdaptationDecision::DirectExactMatch ||
               decision == AbiAdaptationDecision::StrictModernCallerAllowed ||
               decision == AbiAdaptationDecision::ProvenHistoricalAbiAdapted ||
               decision == AbiAdaptationDecision::AuthorisedCompatibilityDefaultAdapted;
    }

    [[nodiscard]] constexpr bool RequiresSlotAppend() const noexcept {
        return appendCount != 0u &&
               (decision == AbiAdaptationDecision::ProvenHistoricalAbiAdapted ||
                decision == AbiAdaptationDecision::AuthorisedCompatibilityDefaultAdapted);
    }
};

[[nodiscard]] constexpr AbiAdaptationOutcome EvaluateHistoricalAbiContract(
    const Record& rec,
    std::uint32_t callerArgCount) noexcept {
    AbiAdaptationOutcome out{};
    out.requiredMinArgs = rec.minArgs;
    out.requiredMaxArgs = rec.maxArgs;
    out.suppliedArgs = callerArgCount;
    out.fabricatedDefaultsUsed = false;

    if (rec.ContractKind() == AbiContractKind::UnsupportedAbiTransition) {
        out.decision = AbiAdaptationDecision::RejectedUnverifiedAbiShift;
        return out;
    }
    if (rec.minArgs == kUnobservedCount || rec.maxArgs == kUnobservedCount) {
        out.decision = AbiAdaptationDecision::DirectExactMatch;
        return out;
    }
    if (callerArgCount < rec.minArgs) {
        // User-authorised practical policy (2026-12-09), not a proven historical
        // default. Both exact editions unpack arg1 as f32, save vehicle+0x334,
        // and use it as upward ground-search extent. Legacy command 0xDA1154;
        // Enhanced handler 0x22705A0 -> 0xEB7B40 -> virtual slot 0x658.
        // Keep the handle and Boolean return ABI; never adapt direct-modern calls.
        if (rec.inputHash == 0x49733E92263139D1ull &&
            rec.targetHash == 0x1DE99C193C7EC64Bull &&
            callerArgCount == 1u && rec.minArgs == 2u && rec.maxArgs == 2u &&
            rec.minRets == 1u && rec.maxRets == 1u &&
            rec.ContractKind() == AbiContractKind::ExactSlotContract &&
            rec.HasStaticHandler() && rec.HasStrictModernAbiContract()) {
            out.decision = AbiAdaptationDecision::AuthorisedCompatibilityDefaultAdapted;
            out.appendCount = 1u;
            out.appendSlots[0] = 0x40A00000ull; // IEEE-754 binary32 5.0f, zero-extended.
            out.compatibilityDefaultId = "RC4-PRACTICAL-GROUND-UPWARD-EXTENT-5M-V1";
            out.practicalCompatibilityDefaultUsed = true;
            return out;
        }
        if (const auto* proven = FindProvenHistoricalAbiContract(rec, callerArgCount)) {
            out.decision = AbiAdaptationDecision::ProvenHistoricalAbiAdapted;
            out.appendCount = proven->appendCount;
            out.appendSlots[0] = proven->appendSlots[0];
            out.appendSlots[1] = proven->appendSlots[1];
            out.provenContractId = proven->contractId;
            return out;
        }
        out.decision = AbiAdaptationDecision::RejectedMissingModernSlots;
        return out;
    }
    if (callerArgCount > rec.maxArgs) {
        out.decision = AbiAdaptationDecision::RejectedOverflowArgs;
        return out;
    }
    out.decision = rec.HasStrictModernAbiContract()
        ? AbiAdaptationDecision::StrictModernCallerAllowed
        : AbiAdaptationDecision::DirectExactMatch;
    return out;
}

[[nodiscard]] constexpr const char* AbiAdaptationDecisionName(AbiAdaptationDecision d) noexcept {
    switch (d) {
    case AbiAdaptationDecision::DirectExactMatch: return "DIRECT_EXACT_MATCH";
    case AbiAdaptationDecision::StrictModernCallerAllowed: return "STRICT_MODERN_CALLER_ALLOWED";
    case AbiAdaptationDecision::RejectedMissingModernSlots: return "REJECTED_MISSING_MODERN_SLOTS_NO_FABRICATED_DEFAULTS";
    case AbiAdaptationDecision::RejectedOverflowArgs: return "REJECTED_OVERFLOW_ARGS";
    case AbiAdaptationDecision::RejectedUnverifiedAbiShift: return "REJECTED_UNVERIFIED_ABI_SHIFT";
    case AbiAdaptationDecision::ProvenHistoricalAbiAdapted: return "PROVEN_HISTORICAL_ABI_ADAPTED";
    case AbiAdaptationDecision::AuthorisedCompatibilityDefaultAdapted: return "AUTHORISED_COMPATIBILITY_DEFAULT_ADAPTED_HISTORICAL_EQUIVALENCE_UNPROVEN";
    }
    return "UNKNOWN";
}

} // namespace scripthookv_ce::runtime::shce
