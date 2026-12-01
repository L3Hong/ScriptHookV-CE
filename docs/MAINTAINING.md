# Maintaining ScriptHookV CE

Start with the subsystem that owns the behavior. Public exports and calling
conventions form the compatibility boundary; keep game addresses and build
assumptions behind the engine and runtime layers.

| Location | Responsibility |
| --- | --- |
| `src/Compatibility/ScriptHookV.def` | ScriptHookV export names, ordinals and decorated aliases, including production markers |
| `src/Compatibility/ScriptHookVAbi.cpp` | SDK argument handling and delegation to runtime services |
| `src/Core/Core.cpp` | Runtime configuration, state and shutdown requests |
| `src/Loader/` | DirectInput forwarding, startup worker and process admission |
| `src/Engine/GameSignatures.h` | Every searchable game pattern, diagnostic name, expected anchor and stable identifier |
| `src/Engine/BuildCatalog.h` | Registered executable identities, SDK versions, translation and backend selection |
| `src/Runtime/BuildBackend.h` | Shared lifecycle and service contract for edition-specific implementations |
| `src/Runtime/Backends/Legacy3889Backend.cpp` | Existing 3889 runtime binding |
| `src/Engine/BytePattern.h` | Shared strict pattern parser and bounded byte matching |
| `src/Engine/GameImage.h` | Snapshot representation and section-aware scanning |
| `src/Engine/SignatureAudit.h` | Full catalogue audit; reports every pattern before returning a result |
| `src/Engine/GameBuildProfile3889*.h` | Build fingerprint, layout offsets, exact instruction evidence and subsystem metadata |
| `src/Engine/GameBuildResolver.cpp` | Dispatch to the selected build's address resolver |
| `src/Engine/Legacy3889Resolver.h` | Exact 3889 instruction decoding and address verification |
| `src/Engine/WindowsImageSnapshot.h` | Bounded read-only Windows PE snapshots |
| `src/Engine/GameBuildContextWin.h` | Shared immutable context storage and backend dispatch |
| `src/Engine/Legacy3889ContextWin.h` | Current build's live page/TLS/native validation and publication |
| `src/Runtime/` | Native dispatch, registration, translation, scripts, globals, input and entity pools |
| `src/Graphics/` | Graphics activation, callback ownership, rendering and shutdown |
| `src/CMakeLists.txt` | Runtime implementation files, grouped by subsystem |
| `tests/` | Offline engine regressions and frozen DLL export manifests |

## Startup and update diagnosis

1. `AsiLoader.cpp` recognizes the process and reads the executable fingerprint.
2. `StartupSignatureAudit.cpp` takes a read-only snapshot and scans the catalogue
   on the loader worker, after loader-lock release. Look for
   `SignatureAudit.Startup` in `ScriptHookV-CE.log`. Valid updated executables
   receive a diagnostic audit against registered catalogues for their edition before
   the fingerprint gate rejects unsupported builds. This helps identify moved
   anchors without configuring the runtime. Missing edition catalogues are logged.
   Snapshot allocation is capped at 512 MiB.
3. Supported builds continue into graphics observation and the existing Story Mode stability checks.
   The early audit publishes no context and installs no hooks. Early game code
   can still be encoded, so an early mismatch is provisional.
4. When Story Mode is stable, the resolver takes a fresh snapshot and scans again.
   It authenticates instruction bytes, decoded RIP targets, vtables, sections,
   live pages, native registration and TLS before publishing a context.
5. Hooks, ASI admission and each native invocation retain their existing owner,
   thread, Story Mode and lifetime checks.

Each signature report contains a name, match count and expected RVA. Rejected
patterns include up to eight candidate RVAs when matches exist. A missing
anchor, excessive match count or malformed pattern is reported individually.
Some short patterns legitimately repeat; the exact-build anchor and independent
instruction evidence select the valid path. A match at a new address alone does
not establish compatibility.

The startup audit deliberately does not cache addresses. Otherwise an early
snapshot could permanently reject code that becomes available later, or stale
addresses could reach the scheduler. The final resolver also reports the full
catalogue before it checks exact instruction evidence.

## Updating game support

For an existing supported build, edit searchable byte patterns only in
`GameSignatures.h`. Each catalogue row associates its pattern with the profile's
expected RVA, a log name and a `SignatureId`. The existing 3889 table checks its
enum order at compile time. The shared audit accepts different sets/counts per
profile and rejects duplicate semantic identifiers.

For a new game version or edition, follow [Adding builds](ADDING_BUILDS.md).
Profiles select executable identity, signatures, translation and backend explicitly.
The existing 3889 implementation remains versioned; shared startup code no longer
selects that version directly. Changing a build number or finding seven patterns
is insufficient: globals, TLS, pools, instruction semantics, graphics and hook
ownership must agree too. Current verified implementation coverage is Legacy 3889.

Exact byte probes in profiles are validation evidence, rather than wildcard
search patterns. Keep their full bytes and layout assertions when updating them.
Graphics activation and DXGI identity have their own evidence because they
depend on runtime decoding and the installed Windows module. They must continue
to be checked at their existing activation boundaries.

`SignatureDatabase` is a legacy internal helper with no production callers; its
file loader is not a runtime signature override or the game catalogue. Production
support is compiled and reviewed through `GameSignatures.h` and the profiles.

## Compatibility checks

From a Developer PowerShell:

```powershell
cmake --preset windows-x64-vs2026
cmake --build --preset release-vs2026 --parallel
ctest --preset release-vs2026
cmake --build --preset debug-vs2026 --parallel
ctest --preset debug-vs2026
```

CTest is enabled by default. Configure with `-DBUILD_TESTING=OFF` to build only
the runtime and SDK. Tests do not enable alternate production policies or launch
GTA V. The export tests inspect binaries with MSVC `dumpbin`, without loading or
executing either DLL. They verify all names and ordinals, plus alias addresses
when both names are exported.

The build also links `sdk-link-check` against every SDK declaration, including
both `scriptUnregister` overloads. This checks decorated imports and the generated
import library. The module is never loaded or executed.

The manifests freeze the pre-refactor binaries' 47 ScriptHookV and five DirectInput
exports. Do not regenerate them to make a regression pass. Export checks protect
the binary entry points; they do not prove game behavior or plugin compatibility.
Before releasing a changed runtime, validate script registration, WAIT/resume,
native calls, globals, keyboard input, pool behavior, texture drawing, Present
callbacks, script reload and shutdown in the supported game with representative
ASIs. Keep the limitations in `COMPATIBILITY.md` current.

## Source style

Use the checked-in `.clang-format` for handwritten C++ headers and sources.
It expands compressed control flow, uses four-space indentation and keeps
include order. Do not format the generated `NativeTranslation3889.inc` table.
Keep public declarations synchronized with their SDK copies where applicable.
Small behavioral changes should have small diffs; avoid redesigning ownership
and synchronization while updating addresses.
