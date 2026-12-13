#include "Engine/Enhanced1158GraphicsProfile.h"
#include <windows.h>
#include <psapi.h>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace pres = scripthookv_ce::game::enhanced1158::presentation;

namespace {
void Check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

struct FakeImage {
    std::uintptr_t base{};
    std::unordered_map<std::uintptr_t, std::vector<unsigned char>> spans;
};

bool FakeRead(void *ctx, std::uintptr_t address, void *out, std::size_t size) noexcept {
    const auto *img = static_cast<const FakeImage *>(ctx);
    auto it = img->spans.find(address);
    if (it == img->spans.end() || it->second.size() < size)
        return false;
    std::memcpy(out, it->second.data(), size);
    return true;
}

bool LocalRead(void *, std::uintptr_t address, void *out, std::size_t size) noexcept {
    SIZE_T read{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address), out, size, &read) &&
           read == size;
}
} // namespace

int main() {
    try {
        // 1. All 7 game-image probes pass on exact attested bytes and fail closed on any single-byte drift.
        FakeImage game{0x140000000ull, {}};
        for (const auto &probe : pres::Probes) {
            game.spans[game.base + probe.rva] =
                std::vector<unsigned char>(probe.bytes.begin(), probe.bytes.end());
        }
        Check(pres::Evidence(game.base, FakeRead, &game), "Exact 7-probe game evidence rejected");
        for (const auto &probe : pres::Probes) {
            auto &buf = game.spans[game.base + probe.rva];
            buf[buf.size() - 1] ^= 0xff;
            Check(!pres::Evidence(game.base, FakeRead, &game), "Mutated game probe accepted");
            buf[buf.size() - 1] ^= 0xff;
        }
        Check(pres::Evidence(game.base, FakeRead, &game), "Restored game evidence rejected");

        // 2. Direct game execute callers: only the 3 attested RVAs pass.
        Check(pres::IsGameExecuteReturn(game.base, game.base + pres::ExecuteReturn), "ExecuteReturn rejected");
        Check(pres::IsGameExecuteReturn(game.base, game.base + pres::ExecuteBatchReturn), "ExecuteBatchReturn rejected");
        Check(pres::IsGameExecuteReturn(game.base, game.base + pres::ExecuteSingleReturn), "ExecuteSingleReturn rejected");
        Check(!pres::IsGameExecuteReturn(game.base, game.base + pres::ExecuteBatchReturn + 1),
              "Unattested game RVA accepted");
        Check(!pres::IsGameExecuteReturn(0, pres::ExecuteReturn), "Zero base accepted");

        // 3. DXGI Present-internal caller attestation: exact bytes & image size required, fail-closed otherwise.
        FakeImage dxgi{0x7ffc25fd0000ull, {}};
        dxgi.spans[dxgi.base + pres::DxgiExecuteProbeRva] =
            std::vector<unsigned char>(std::begin(pres::DxgiExecuteBytes), std::end(pres::DxgiExecuteBytes));
        Check(pres::DxgiExecuteEvidence(dxgi.base, pres::DxgiImageSize, FakeRead, &dxgi),
              "Exact DXGI execute probe rejected");
        Check(!pres::DxgiExecuteEvidence(dxgi.base, pres::DxgiImageSize + 0x1000, FakeRead, &dxgi),
              "Wrong DXGI SizeOfImage accepted");
        dxgi.spans[dxgi.base + pres::DxgiExecuteProbeRva][28] = 0x58; // mutate [rax+0x50] -> [rax+0x58]
        Check(!pres::DxgiExecuteEvidence(dxgi.base, pres::DxgiImageSize, FakeRead, &dxgi),
              "Mutated DXGI vtable slot accepted");
        dxgi.spans[dxgi.base + pres::DxgiExecuteProbeRva][28] = 0x50;

        // 4. QualifiedExecuteCaller enforces insidePresent=true for DXGI and rejects arbitrary callers.
        const auto dxgiCaller = dxgi.base + pres::DxgiExecuteReturn;
        Check(pres::QualifiedExecuteCaller(game.base, dxgiCaller, game.base + pres::ExecuteBatchReturn, false),
              "Game batch caller rejected outside Present");
        Check(pres::QualifiedExecuteCaller(game.base, dxgiCaller, game.base + pres::ExecuteSingleReturn, false),
              "Game single caller rejected outside Present");
        Check(!pres::QualifiedExecuteCaller(game.base, dxgiCaller, dxgiCaller, false),
              "DXGI caller accepted OUTSIDE Present");
        Check(pres::QualifiedExecuteCaller(game.base, dxgiCaller, dxgiCaller, true),
              "Attested DXGI caller rejected INSIDE Present");
        Check(!pres::QualifiedExecuteCaller(game.base, 0, dxgiCaller, true),
              "Unattested DXGI caller accepted");
        Check(!pres::QualifiedExecuteCaller(game.base, dxgiCaller, dxgiCaller + 4, true),
              "Wrong DXGI RVA accepted inside Present");

        // 5. Verify live installed system dxgi.dll if matching this machine's pinned build (non-fatal if OS updates).
        HMODULE sysDxgi = LoadLibraryW(L"dxgi.dll");
        if (sysDxgi) {
            MODULEINFO info{};
            if (GetModuleInformation(GetCurrentProcess(), sysDxgi, &info, sizeof info) &&
                info.SizeOfImage == pres::DxgiImageSize) {
                Check(pres::DxgiExecuteEvidence(reinterpret_cast<std::uintptr_t>(sysDxgi), info.SizeOfImage, LocalRead),
                      "Installed matching-size dxgi.dll failed execute call-site attestation");
            }
            FreeLibrary(sysDxgi);
        }

        std::cout << "Enhanced graphics qualification: 7 game probes, DXGI attestation, and fail-closed gates passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
