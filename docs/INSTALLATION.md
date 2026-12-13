# Installation and removal

## Requirements

Windows x64; the exact supported Legacy 1.0.3889.0 or Enhanced 1.0.1158.16 executable; the current supported Microsoft Visual C++ x64 Redistributable; working game graphics drivers. Obtain Microsoft dependencies from Microsoft. This package does not install them.

## Legacy layout

```text
Grand Theft Auto V Legacy/
  GTA5.exe                         (your existing game)
  ScriptHookV.dll
  dinput8.dll
  NativeTranslation_CE_legacy-1.0.3889.0.shce.bin
  YourPlugin.asi                   (installed separately)
```

## Enhanced layout

```text
Grand Theft Auto V Enhanced/
  GTA5_Enhanced.exe                 (your existing game)
  ScriptHookV.dll
  dinput8.dll
  NativeTranslation_CE_enhanced-1.0.1158.16.shce.bin
  YourPlugin.asi                   (installed separately)
```

1. Close the game and launcher. Back up any existing runtime, loader and native table. Never replace deployed files while the game runs.
2. Extract the chosen edition ZIP. Copy the three files from `game-root/` beside the matching executable. Do not copy a containing package directory into the game root.
3. Add compatible ASIs separately. Root-directory ASIs precede the non-recursive `ASI` subdirectory; duplicate filenames select the root copy. Do not retain competing loaders.
4. Use Rockstar Games Launcher, non-elevated, BattlEye disabled through its supported Story Mode configuration. This project does not provide an anti-cheat bypass.

## Uninstall or roll back

Exit the game. Remove the exact three files installed for your edition and restore previous files from backup. Preserve unrelated files. ASI settings and saves belong to their plugins and are not removed by uninstalling this runtime. If you changed plugin key bindings for testing, restore those settings separately.

## Diagnostics

Production logging is lightweight. Read the game-root log or its LocalAppData fallback. Do not infer successful graphics rendering from hook installation or a returned texture ID alone. An unsupported build/table/interface is rejected; replacing verification data with guessed values is unsupported.
