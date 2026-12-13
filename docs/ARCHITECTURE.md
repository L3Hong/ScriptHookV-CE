# ScriptHookV CE production architecture

Implementation reference: ce76713d9031f3ebd0789b049173a25ac09b5a5e (RC5.1). This guide describes that production path, not older helper classes merely retained in the source tree.

## Components and public contracts

One runtime core supports two exact executable backends: Legacy 1.0.3889.0 and Enhanced 1.0.1158.16. The project DirectInput proxy is the ASI loader entry. The SDK contains `scripthookv/script.h`, `scripthookv/graphics.h` and `scripthookv_ce/modern_sdk.h`; a generated native-wrapper database is not bundled.

The frozen PE has **51 exported names**. These include **24 historical SDK contracts at original ordinals 1-24** and **four modern extension contracts at ordinals 140-143**, plus compatibility aliases and production markers. These counts describe different things; the runtime does not promise 51 distinct stable SDK contracts. `ScriptHookV.def` and EXPORTS.md record exact names and ordinals.

## Loading and startup

`DInput8Proxy.cpp` starts a bootstrap worker which loads the adjacent ScriptHookV.dll. System DirectInput forwarding loads the system DLL through its separate once-initialized forwarding path. Runtime initialization is in the worker, not script execution under loader lock.

`AsiLoader.cpp` fingerprints the executable, selects an exact compiled profile/backend, initializes independent SHCE translation and requests graphics preparation. It configures the edition Story gate. Legacy then verifies its six readiness-dependent instruction probes in a separate startup phase: 250 ms pacing and a 120,000 ms timeout, latching success. This timeout is specifically for instruction evidence, not a universal deadline for reaching Story Mode. The Story readiness/stability loop waits for an allowed stable state or shutdown. After bootstrap admission, graphics startup finishing has its own bounded wait; the worker then returns rather than running periodic integrity audits.

The verified game dispatch/WAIT boundary owns ASI discovery and script execution. Loading is non-recursive, game-root first, with case-insensitive filename deduplication before the ASI subdirectory. Unknown executable identities, invalid evidence and unsupported interfaces fail closed.

## Native translation and handler resolution

`NativeRuntime::ConfigureShceFile/Buffer` validates the exact edition, executable digest, production format flags and record structure, then publishes an immutable SHCE snapshot using ImmutableHashTable lookup. `SetResolver` builds an immutable handler table from unique targets at configuration time. `Resolve` reads that published table; ordinary calls do not traverse live registration chains or re-audit handler instructions/pages.

The source still contains the older NativeTranslationCache, HandlerResolutionWatch and HandlerValidationCache template definitions; some compatibility includes remain. They are **not the active RC5.1 translation/resolution/per-turn validation pipeline**. Their presence is not evidence of runtime instantiation. NativeRuntime uses independent SHCE only; NativeTranslation.cpp exposes no inherited evidence pairs and no historical passthrough fallback.

Historical native calls use fiber-local argument/result state and the preserved ABI adapter contracts. Modern calls use a direct target hash and exact expected argument count. Unresolved mappings, unsafe adaptation and invalid execution context reject. No hash pair alone establishes a safe pointer or native signature.

## Scheduling and current ownership

`Register` and `RegisterAdditional` establish function-to-module identity and pin code using GetModuleHandleExW at registration. `Tick` copies the stored functionVerified result into the active script scope. `CurrentFunctionBelongsToModule` reads that stored result together with current module/fiber state; it does not call GetModuleHandleExW on each resume.

The scheduler checks current owner/main-fiber, reentry, stopped state and wake times. Ordered storage and retained scratch avoid repeated sorting and unnecessary steady-state allocation. Registry access still uses a mutex and shared ownership; registration changes, first fiber creation and capacity growth can allocate. This is not a blanket lock-free or allocation-free claim.

At each actual WAIT entry, current caller/TLS/Story/execution state is qualified as required by the backend. That dynamic scope is used by native calls, which retain current owner, module admission, fiber, generation and stop checks. This is distinct from recurring static structural verification. Keyboard and Present callbacks are external callback scopes and cannot acquire native invocation permission merely by running in-process.

## Graphics and mutable state

Legacy uses the verified D3D11 swapchain path. Enhanced uses exact D3D12 interface/caller profiles and documented active queue receivers, then D3D11On12 for requested overlay rendering. Queue acquisition qualifies a new receiver; a matching owned queue uses the fast path. A bound chain avoids repeatedly qualifying unrelated queues. Current attested DXGI caller 0x4f7a is tied to its exact module profile and is not interchangeable with historical 0x524a.

`ClearCapturedQueueLocked` clears the published queue pointer **before releasing** its old COM reference. Replacement clears the old identity, takes ownership of the new reference and only then publishes it. Describing this as release-before-clear would invert the implemented lifetime invariant.

Present/Execute hooks always preserve original game forwarding. With no requested overlay work, overlay processing returns early. Callbacks-only frames can dispatch callbacks without texture GPU work. Active rendering, resize/device-loss recovery and shutdown still require context/owner/lifetime checks and appropriate locking. Resize can drain wrapped resources on the caller's resize thread under frame exclusion; not every teardown action is restricted to a single render thread. Texture duration and instance expiry follow the actual draw contract, not a universal fixed lifetime for every texture.

## Pools, safety and acceptance scope

Pool/global/handle operations use the active backend and current admitted script context. Requested pool work validates mutable headers, bounds, ownership and live object state; it is not a background full-pool audit on every tick. Plugins remain responsible for pointer validity and bounded cooperative work. Callback/module pinning is lifetime protection, not a sandbox between arbitrary in-process ASIs.

Production configuration rejects research instrumentation and requires independent SHCE. There is no replacement periodic integrity timer. Dynamic execution and lifetime checks remain essential and are not described as eliminated.

Both editions passed owner-confirmed sole-trainer functionality, graphics, texture and responsiveness acceptance with captured exit code 0. Legacy multi-ASI received owner-confirmed manual PASS; its actual process exit code and final per-client measurement totals were not captured. Enhanced additional multi-ASI was owner-waived and NOT RUN. No universal ASI or measured zero-overhead/FPS claim is made.

See [maintenance](MAINTAINING.md), [future updates](FUTURE-UPDATE-PROCEDURE.md), [SDK contracts](../SDK.md) and [the export inventory](../EXPORTS.md).
