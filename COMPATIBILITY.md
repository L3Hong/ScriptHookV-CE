# ScriptHookV CE compatibility

| Area | Scope |
| --- | --- |
| Game | GTA V Legacy 1.0.3889.0 x64, exact fingerprint |
| Mode | Story Mode only |
| SDK | 24 compatible decorated exports, original ordinals 1–24 |
| Plugins | One-time discovery beside `GTA5.exe` and in its `ASI` subdirectory |
| Scheduling | Validated owner-thread script fibers; cooperative WAIT |
| Graphics | D3D11; validated DXGI targets and callback lifetime |
| Textures | Legacy D3DX11 upload dependency; failure denies upload |
| Unloading | Runtime and plugin callback code pinned until exit |

Native calls require fresh thread, TLS, Story, script, program, module and
handler validation. Cached permission applies only within a validated dynamic
WAIT entry. Keyboard and Present callbacks do not gain native invocation rights.
Pool access retains category, ownership, lifetime, code and handle checks; an
export's presence does not authorize arbitrary game pointer access.

Discovery is nonrecursive. Root plugins load before `ASI` plugins, with each
directory sorted by filename. Case-insensitive duplicate filenames select the
root copy; aliases of the same physical file are suppressed. Both directories
are scanned before any plugin is loaded. A discovery error does not trigger a
partial load or an automatic retry.

Graphics contains an exact profile for DXGI 10.0.26100.9711 and structural
validation paths. Compatibility with every Windows update, driver, renderer or
overlay has not been established. Unsupported conditions fail closed.

The original NativeTrainer has historical functional validation with inherited
code. Its binaries and SDK archive are not included. The maintainer reports a
successful in-game test of the updated runtime for the 0.1.1 preview. The exact
plugin set and individual test cases were not recorded, so this does not establish
complete coverage of shutdown, cleanup or every SDK feature. No performance or
universal plugin compatibility claim is made. String-return lifetimes, broader
native signatures and all pool workloads have not been exhaustively verified.

GTA V Enhanced, other game versions, Online, anti-cheat bypass and hot reload are
unsupported. `nativeCanExecuteInThisContext()` retains the compatibility return
value and is not a permission token. `scriptsAreLaunchedUsingReloading()` returns
false. Unknown builds return an unknown game version and deny runtime activation.
