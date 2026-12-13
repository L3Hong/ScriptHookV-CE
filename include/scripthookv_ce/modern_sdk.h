#pragma once

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

// Versioned ScriptHookV CE Modern SDK Extension API (v1).
// Additive CE-only exports (@140..@143); all 24 historical ScriptHookV SDK exports
// and ordinals (@1..@24) remain strictly unchanged.
//
// Design contract:
// - Direct modern target-build native hashes ONLY (no historical alias lookup, no double translation).
// - Strict target-build ABI argument-count validation (zero fabricated defaults).
// - Fail-closed on unsupported builds, missing SHCE tables, or ABI mismatches.

struct ShceModernRuntimeInfoV1 {
    std::uint32_t structSize;
    std::uint32_t apiVersion;
    std::uint32_t shceLoaded;
    std::uint32_t edition;      // 0 = Unknown, 1 = Legacy, 2 = Enhanced
    std::uint32_t recordCount;
    std::uint32_t tableFlags;
    char buildId[32];
    std::uint8_t exeSha256[32];
};

#if defined(SCRIPTHOOKV_CE_BUILD)
#define SHCE_MODERN_API __declspec(dllexport)
#else
#define SHCE_MODERN_API __declspec(dllimport)
#endif

SHCE_MODERN_API bool shceQueryModernRuntimeInfoV1(ShceModernRuntimeInfoV1* outInfo);
SHCE_MODERN_API bool shceModernNativeInitV1(std::uint64_t modernTargetHash, std::uint32_t expectedArgCount);
SHCE_MODERN_API bool shceModernNativePush64V1(std::uint64_t value);
SHCE_MODERN_API std::uint64_t* shceModernNativeCallV1();

#ifdef __cplusplus
}
#endif
