# Contributing to ScriptHookV CE

Keep changes focused and preserve the supported-build, Story Mode, TLS, thread,
module, hook ownership and lifetime checks. Do not broaden native invocation
permission or add unsupported game layouts without validation.

Build Release with the documented MSVC toolchain. Explain behavior changes and
their verification in a contribution. Keep private game data, proprietary SDK
archives, binaries, dumps, research material and local configuration out of the
repository. Do not submit code or data without the necessary redistribution rights.

Use `.clang-format`, four-space indentation and concise comments for
ABI, synchronization, ownership and engine assumptions. Avoid cosmetic rewrites
of working runtime logic.

Read [the maintenance guide](docs/MAINTAINING.md) before changing build profiles,
signatures, startup admission or export definitions. Run the CTest export and
engine regression checks with the build you submit.

Compatibility reports should include the exact game version, compiler/build
identity, Windows version, installed ASIs and relevant log excerpts. Remove
personal paths and private information before sharing logs. Test only in Story
Mode; do not submit Online or anti-cheat bypass changes.

The distributed RC5.1 binaries have the acceptance coverage documented in the
release notes. New builds require their own validation and must not inherit that
acceptance claim solely from their source ancestry.
