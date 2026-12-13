#include "Engine/MemoryValidation.h"
#include "Engine/BoundedMemoryQuery.h"
#include "Runtime/NativeTranslation.h"
#include "Runtime/ShceAbiAdapter.h"
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
void Check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

// Reference pre-refactor (e802b60) predicates verified exhaustively across all
// 4096 low-12-bit Windows protection flag combinations.
constexpr bool RefAccessible(DWORD p) noexcept { return (p & (PAGE_GUARD | PAGE_NOACCESS)) == 0; }
constexpr bool RefExecutable(DWORD p) noexcept {
    if (!RefAccessible(p))
        return false;
    const DWORD a = p & 0xffu;
    return a == PAGE_EXECUTE || a == PAGE_EXECUTE_READ || a == PAGE_EXECUTE_READWRITE || a == PAGE_EXECUTE_WRITECOPY;
}
constexpr bool RefReadableExecutable(DWORD p) noexcept {
    if (!RefAccessible(p))
        return false;
    const DWORD a = p & 0xffu;
    return a == PAGE_EXECUTE_READ || a == PAGE_EXECUTE_READWRITE || a == PAGE_EXECUTE_WRITECOPY;
}
constexpr bool RefImageData(DWORD p) noexcept {
    if (!RefAccessible(p))
        return false;
    const DWORD a = p & 0xffu;
    return a == PAGE_READONLY || a == PAGE_READWRITE || a == PAGE_WRITECOPY || a == PAGE_EXECUTE_WRITECOPY ||
           a == PAGE_EXECUTE_READWRITE;
}
constexpr bool RefWritable(DWORD p) noexcept {
    if (!RefAccessible(p))
        return false;
    const DWORD a = p & 0xffu;
    return a == PAGE_READWRITE || a == PAGE_WRITECOPY || a == PAGE_EXECUTE_READWRITE || a == PAGE_EXECUTE_WRITECOPY;
}
constexpr bool RefDataWritable(DWORD p) noexcept {
    if (!RefAccessible(p))
        return false;
    const DWORD a = p & 0xffu;
    return a == PAGE_READWRITE || a == PAGE_WRITECOPY;
}
constexpr bool RefPrivateDataReadable(DWORD p) noexcept {
    if (!RefAccessible(p))
        return false;
    const DWORD a = p & 0xffu;
    return a == PAGE_READONLY || a == PAGE_READWRITE || a == PAGE_WRITECOPY;
}

void DummyCodeTarget() noexcept {}

void TestExhaustiveProtectionTruthTables() {
    using namespace scripthookv_ce::memory;
    for (DWORD p = 0; p < 0x1000u; ++p) {
        Check(IsAccessible(p) == RefAccessible(p), "IsAccessible mismatch");
        Check(IsExecutable(p) == RefExecutable(p), "IsExecutable mismatch");
        Check(IsReadableExecutable(p) == RefReadableExecutable(p), "IsReadableExecutable mismatch");
        Check(IsImageDataReadable(p) == RefImageData(p), "IsImageDataReadable mismatch");
        Check(IsWritable(p) == RefWritable(p), "IsWritable mismatch");
        Check(IsDataWritable(p) == RefDataWritable(p), "IsDataWritable mismatch");
        Check(IsPrivateDataReadable(p) == RefPrivateDataReadable(p), "IsPrivateDataReadable mismatch");
    }
    // Explicitly confirm guard/no-access/execute-only edge cases.
    Check(!IsImageDataReadable(PAGE_EXECUTE_READ), "PAGE_EXECUTE_READ must not pass IsImageDataReadable");
    Check(!IsReadableExecutable(PAGE_EXECUTE), "PAGE_EXECUTE must not pass IsReadableExecutable");
    Check(IsExecutable(PAGE_EXECUTE), "PAGE_EXECUTE must pass IsExecutable");
    Check(!IsDataWritable(PAGE_EXECUTE_READWRITE), "PAGE_EXECUTE_READWRITE must not pass IsDataWritable");
    Check(IsWritable(PAGE_EXECUTE_READWRITE), "PAGE_EXECUTE_READWRITE must pass IsWritable");
    Check(!IsWritable(PAGE_READWRITE | PAGE_GUARD), "PAGE_GUARD must fail IsWritable");
    Check(!IsExecutable(PAGE_EXECUTE_READ | PAGE_GUARD), "PAGE_GUARD must fail IsExecutable");
    Check(!IsPrivateDataReadable(PAGE_NOACCESS), "PAGE_NOACCESS must fail IsPrivateDataReadable");
}

void TestVirtualMemoryAndPinning() {
    using namespace scripthookv_ce::memory;
    using scripthookv_ce::game::BoundedMemoryQuery;

    HMODULE self = GetModuleHandleW(nullptr);
    Check(self != nullptr, "Self module missing");
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    Check(kernel != nullptr && kernel != self, "kernel32 module missing");

    const void *codeAddr = reinterpret_cast<const void *>(&DummyCodeTarget);
    Check(IsExecutableCodePage(codeAddr), "Valid image function failed IsExecutableCodePage");
    Check(IsExecutableImageCode(codeAddr, self, true), "Valid image function failed IsExecutableImageCode");
    Check(!IsExecutableImageCode(codeAddr, kernel, true), "Wrong AllocationBase accepted by IsExecutableImageCode");
    HMODULE pinned{};
    Check(IsPinnedExecutableImageCode(codeAddr, &pinned, true) && pinned == self,
          "IsPinnedExecutableImageCode failed on self code");

    Check(!IsExecutableCodePage(nullptr), "Null accepted by IsExecutableCodePage");
    Check(!IsExecutableImageCode(nullptr, self, true), "Null accepted by IsExecutableImageCode");
    Check(!PinModuleAtAddress(nullptr), "Null accepted by PinModuleAtAddress");

    // Private RW heap allocation must pass WritableVector-style range checks,
    // fail MEM_IMAGE code checks, and fail guard-page / cross-page boundary checks.
    auto *pages = static_cast<unsigned char *>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(pages != nullptr, "VirtualAlloc failed");
    struct Guard {
        void *p;
        ~Guard() { VirtualFree(p, 0, MEM_RELEASE); }
    } guard{pages};

    Check(!IsExecutableCodePage(pages), "Private RW page passed IsExecutableCodePage");
    Check(!IsExecutableImageCode(pages, nullptr, false), "Private RW page passed IsExecutableImageCode");
    Check(!IsPinnedExecutableImageCode(pages, nullptr, false), "Private RW page passed IsPinnedExecutableImageCode");

    const auto baseAddr = reinterpret_cast<std::uintptr_t>(pages);
    Check(BoundedMemoryQuery::Range(baseAddr, 20, [](const auto &pg) noexcept { return IsWritable(pg.protection); }),
          "Committed RW vector range rejected");
    // Cross-page boundary spanning page 0 (RW) -> page 1 (RW) must pass.
    Check(BoundedMemoryQuery::Range(baseAddr + 4088, 20,
                                    [](const auto &pg) noexcept { return IsWritable(pg.protection); }),
          "Cross-page RW vector range rejected");

    // Protecting page 1 as PAGE_READONLY or PAGE_GUARD must reject cross-page writes.
    DWORD oldProt{};
    Check(VirtualProtect(pages + 4096, 4096, PAGE_READONLY, &oldProt) != 0, "VirtualProtect RO failed");
    Check(!BoundedMemoryQuery::Range(baseAddr + 4088, 20,
                                     [](const auto &pg) noexcept { return IsWritable(pg.protection); }),
          "Cross-page RW->RO vector write accepted");
    Check(VirtualProtect(pages + 4096, 4096, PAGE_READWRITE | PAGE_GUARD, &oldProt) != 0,
          "VirtualProtect GUARD failed");
    Check(!BoundedMemoryQuery::Range(baseAddr + 4088, 20,
                                     [](const auto &pg) noexcept { return IsWritable(pg.protection); }),
          "Cross-page RW->GUARD vector write accepted");
    Check(VirtualProtect(pages + 4096, 4096, PAGE_READWRITE, &oldProt) != 0, "VirtualProtect restore failed");

    // Private executable page (MEM_PRIVATE + PAGE_EXECUTE_READ) must pass IsExecutableCodePage
    // (preserving ScriptHookVAbi::ExecutableHandler semantics) while failing IsExecutableImageCode.
    Check(VirtualProtect(pages, 4096, PAGE_EXECUTE_READ, &oldProt) != 0, "VirtualProtect RX failed");
    Check(IsExecutableCodePage(pages), "Private RX page failed IsExecutableCodePage");
    Check(!IsExecutableImageCode(pages, nullptr, true), "Private RX page passed IsExecutableImageCode");
    Check(VirtualProtect(pages, 4096, PAGE_READWRITE, &oldProt) != 0, "VirtualProtect restore RW failed");

    // Overflow & low-address bounds must fail closed.
    Check(!BoundedMemoryQuery::Range(0x100, 20, [](const auto &pg) noexcept { return IsWritable(pg.protection); }),
          "Low address accepted");
    Check(!BoundedMemoryQuery::Range((std::numeric_limits<std::uintptr_t>::max)() - 8, 20,
                                     [](const auto &pg) noexcept { return IsWritable(pg.protection); }),
          "Overflow range accepted");
}

void TestTeleportNativeContracts() {
    using namespace scripthookv_ce::runtime;
    // Independent exact-slot fixtures, not the old translation source. The
    // proven ground-coordinate adapters preserve original inputs and append
    // only the independently established slots.
    for (const auto &contract : shce::kProvenHistoricalAbiContracts) {
        shce::Record record{contract.historicalInputHash, contract.verifiedModernTargetHash,
            contract.targetArgCount, contract.targetArgCount, 1, 1,
            shce::kAbiFlagStaticHandlerPresent | shce::kAbiFlagScriptSigObserved |
            shce::kAbiFlagSigConsistent | shce::kAbiFlagStrictModernAbiContract};
        const auto outcome = shce::EvaluateHistoricalAbiContract(record, contract.callerArgCount);
        Check(outcome.Permitted() && outcome.RequiresSlotAppend(), "Independent historical ABI contract lost");
        record.inputHash = record.targetHash;
        Check(!shce::EvaluateHistoricalAbiContract(record, contract.callerArgCount).Permitted(),
              "Historical defaults applied to direct modern teleport/input");
    }
    Check(translation::EvidencePairs().empty(), "RC5 compiled historical translation data");
    Check(!translation::Translate(1, translation::Profile::Enhanced1158_16).PermitsLookup(),
          "RC5 retained a fallback translation path");
}

} // namespace

int main() {
    try {
        TestExhaustiveProtectionTruthTables();
        TestVirtualMemoryAndPinning();
        TestTeleportNativeContracts();
        std::cout << "memory-validation-regressions PASS\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
