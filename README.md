# ScriptHookV CE

ScriptHookV CE is an independent Windows x64 runtime, ASI loader and C++ SDK for Grand Theft Auto V **Story Mode**.

## Supported executables

| Edition | Version | Executable | Graphics |
|---|---|---|---|
| Legacy |1.0.3889.0|`GTA5.exe`|DirectX 11|
| Enhanced |1.0.1158.16|`GTA5_Enhanced.exe`|DirectX 12 with D3D11On12 interop|

Only the exact supported executable profiles are admitted. Other game revisions, GTA Online and anti-cheat bypass are unsupported. ScriptHookV CE does not replace game files or provide game content.

## Download and install

Choose the ZIP for your edition. Exit the game and launcher before changing installation files. Back up existing `ScriptHookV.dll`, `dinput8.dll` and native tables. Copy the **three files inside `game-root/`** beside the matching game executable: `ScriptHookV.dll`, `dinput8.dll`, and that edition's `NativeTranslation_CE_*.shce.bin`.

Install compatible ASIs separately beside the executable or in its `ASI` subdirectory. No trainer is bundled. Use one ASI loader. Disable BattlEye through the launcher's supported single-player setting; launch through Rockstar Games Launcher, non-elevated, into Story Mode. Do not enter GTA Online with the loader installed.

For the dual-edition layout, copy files from only the matching `Legacy/game-root/` or `Enhanced/game-root/` folder. The runtime and loader are identical between editions; the native table differs. Do not copy both tables into one installation.

See [installation and removal](INSTALLATION.md), [compatibility](COMPATIBILITY.md), [release notes](RELEASE_NOTES.md) and [known limitations](KNOWN_LIMITATIONS.md). Verify downloads against `SHA256SUMS.txt`.

## Developer SDK

The separate SDK includes all 24 historical C++ entry points and original ordinals, the four modern CE extension exports, x64 import libraries, and Visual Studio examples. It contains independently authored declarations; it does not bundle another project's SDK or native wrapper database. See [SDK usage](SDK.md).

Scripts yield cooperatively using `scriptWait`. Native calls belong in admitted script execution contexts, not keyboard or Present callbacks. Texture IDs and borrowed pointers are not proof of GPU visibility or permanent ownership. Unknown interfaces and unsupported contexts fail closed.

## Scope of acceptance

The frozen RC5.1 runtime passed owner-confirmed functionality, graphics, texture and responsiveness tests on both supported editions. Legacy multi-ASI testing received an owner-confirmed manual PASS. The additional Enhanced multi-ASI live test was **waived by the owner and was not performed**. Compatibility with every ASI is not guaranteed. See release notes for the evidence limits.

## Troubleshooting and removal

Check `ScriptHookV-CE.log` beside the game, or `%LOCALAPPDATA%/ScriptHookV-CE/ScriptHookV-CE.log` when the primary log is unavailable. Confirm executable version, correct edition table, complete files and absence of competing loaders. To uninstall, exit the game, remove only the three files installed by this release, and restore your backups. Remove separately installed ASIs only if you intend to uninstall those plugins.

## Licence and attribution

Project-authored code and SDK material are supplied under the included MIT licence. Third-party names identify compatibility, not affiliation or endorsement. No Alexander Blade binaries, original NativeTrainer, Rockstar executables/assets, test plugins, Microsoft runtime installers or Microsoft SDK files are included. See `LICENSE` and `THIRD_PARTY_NOTICES.md`.

## Runtime architecture and maintenance

See [production architecture](docs/ARCHITECTURE.md), [maintenance](docs/MAINTAINING.md) and [future update procedures](docs/FUTURE-UPDATE-PROCEDURE.md) for the actual production paths, SDK contract counts and compiled build-profile boundaries. Native table generation alone does not admit a new executable or interface.
