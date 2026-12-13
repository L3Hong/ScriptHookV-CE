# Changelog

## RC5.1 — production release preparation

- Preserves the production runtime's lightweight tick execution, cached native handlers and idle graphics fast paths.
- Uses independently generated SHCE translation tables for both exact supported executables, with no Blade-derived translation payload or fallback.
- Preserves historical x64 ABI contracts and the 24 original SDK export ordinals, alongside four modern SDK extension exports.
- Restores Legacy startup sequencing: readiness-dependent instruction verification waits during bounded startup, then latches success without repeating those instruction checks during normal gameplay.
- Retains Enhanced D3D12 queue capture, D3D11On12 texture rendering, callback and resource-lifetime safeguards.
- Packages historical/modern SDK headers, import libraries and Visual Studio starter projects.

Accepted production binaries are unchanged during release preparation. This documentation update does not introduce runtime behaviour changes.
