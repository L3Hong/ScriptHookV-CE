# Contributing to ScriptHookV CE

Keep changes focused and preserve the supported-build, Story Mode, TLS, thread,
module, hook ownership and lifetime checks. Do not broaden native invocation
permission or add unsupported game layouts without validation.

Build Release with the documented MSVC toolchain. Explain behavior changes and
their verification in a contribution. Keep private game data, proprietary SDK
archives, binaries, dumps, research material and local configuration out of the
repository. Do not submit code or data without the necessary redistribution rights.

Use the surrounding C++ style, four-space indentation and concise comments for
ABI, synchronization, ownership and engine assumptions. Avoid cosmetic rewrites
of working runtime logic.

Compatibility reports should include the exact game version, compiler/build
identity, Windows version, installed ASIs and relevant log excerpts. Remove
personal paths and private information before sharing logs. Test only in Story
Mode; do not submit Online or anti-cheat bypass changes.

The repository is still undergoing provenance review and live acceptance. Do not
represent a new build as an accepted production release without that validation.
