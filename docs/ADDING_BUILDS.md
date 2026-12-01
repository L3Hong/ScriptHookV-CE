# Adding a game build or edition

The supported executable and its implementation are separate choices:

```text
Executable fingerprint
    -> BuildCatalog: exact BuildProfile
        -> GameBuildResolver: address resolver
        -> BuildBackend: runtime and graphics lifecycle
            -> immutable validated GameBuildContext
                -> shared SDK services
```

Only Legacy 1.0.3889.0 is implemented today. Enhanced has no verified profile or
runtime backend. Recognizing an executable version is diagnostic information;
it does not enable any runtime feature.

## Shared entry points

| File | What a new build supplies |
| --- | --- |
| `src/Engine/BuildProfile.h` | Explicit build/backend identifiers and the common metadata contract |
| `src/Engine/BuildCatalog.h` | Name, edition, version, full fingerprint, PE identity, SDK version, translation selection and signature set |
| `src/Engine/GameSignatures.h` | A separate named signature set with that build's expected anchors |
| `src/Engine/GameBuildResolver.cpp` | Explicit dispatch to its address resolver |
| `src/Runtime/BuildBackend.cpp` | Explicit binding between the exact profile and its backend |
| `src/Runtime/Backends/` | Registration, TLS, Story Mode, bootstrap, globals, native adjustments and graphics lifecycle implementation |
| `src/Runtime/NativeTranslation.cpp` | The verified native hash mapping selected by the profile |
| `src/CMakeLists.txt` | New implementation sources |

The loader, core initialization, version exports, global export delegation and
native argument adjustment select through these interfaces. Do not add version
branches to those shared entry points.

## A Legacy update

1. Establish the executable's family, version, image size, timestamp and SHA-256.
   Keep the old entry intact so the existing game version remains supported.
2. Create a named build profile and its layout/evidence headers. Keep searchable
   patterns together in `GameSignatures.h`; attach the appropriate set to the
   new profile. A signature ID describes a semantic role, not a fixed address.
   Backends can have different signature sets and counts.
3. Implement its resolver. Reuse byte matching, PE snapshots, relative decoding,
   report structures and context storage. Independently verify new instruction
   forms, decoded targets, layouts and vtables before constructing a context.
4. Provide its `BuildBackend` and register it explicitly. All callbacks must be
   supplied. The existing backend is named `Legacy3889Backend` because it still
   owns exact 3889 assumptions; adding a catalogue row does not retarget it.
   Extract common routines when the new build demonstrates the same semantics,
   and pass their verified layout data explicitly. Do not rename old offsets to
   generic names and assume they apply to the new build.
5. Select and verify native translation separately. Add its SDK version mapping
   and any SDK declarations needed for the new version enum.
6. Extend the offline fixtures and perform live acceptance before publishing.

The Windows snapshot helper requires an explicit expected image size. Runtime
backends pass their profile's size. Startup diagnostics pass zero to capture a
bounded updated executable without granting admission.

## Enhanced

Use a separate `GameFamily::Enhanced` profile and backend. The family participates
in exact matching; overlapping Legacy and Enhanced build numbers cannot select
each other's profile. The disk inspector can identify a registered edition from
its complete fingerprint even before the family is classified.

Verify the script VM, native registration encoding, native call ABI, TLS, global
addressing, entity pools and hook ownership independently. A matching pattern or
similar version number cannot establish those contracts. The backend interface
lets Enhanced provide its own globals resolver, argument adjustment, context
initialization and scheduler admission without changing the public exports.

Graphics requires its own implementation and validation too. The current
`DevelopmentGraphics`, compositor and graphics SDK service are D3D11-specific.
The backend now owns graphics startup/poll/stop selection, but adding Enhanced
also requires connecting the SDK texture and Present services to the verified
renderer for that edition. If the renderer or call ABI differs, add the relevant
service implementation; a profile entry alone cannot provide it.

## Rejection behavior and tests

- A version-only match, changed fingerprint or absent backend is rejected.
- Ambiguous exact registrations are rejected rather than selecting the first.
- A build cannot implicitly use the Legacy resolver or backend as a fallback.
- Each version-specific backend retains its own exact evidence checks.
- Startup audits use the exact profile when known; otherwise they examine
  registered catalogues for the recognized edition. An absent edition catalogue
  is reported explicitly.

`tests/EngineTests.cpp` exercises complete/partial identity matches, unknown
builds, synthetic Legacy/Enhanced version collisions, ambiguous registration,
per-profile signature auditing and the current backend's instruction evidence.
Synthetic profiles exist only in test-local catalogue spans and never become
production support entries.

Build Release and Debug, run both CTest presets, and keep both DLL export
manifests unchanged. The build also links every existing SDK declaration. Live
acceptance must cover native calls and their return/vector behavior, WAIT,
registration/reload, globals, input, entity pools, graphics and shutdown for each
edition/build being supported.
