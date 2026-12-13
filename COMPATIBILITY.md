# Compatibility

| Item | Supported scope |
|---|---|
| Platform |Windows x64 / MSVC-compatible x64 ASIs|
| Legacy |GTA V1.0.3889.0, `GTA5.exe`, DirectX 11|
| Enhanced |GTA V1.0.1158.16, `GTA5_Enhanced.exe`, DirectX 12/D3D11On12|
| Mode |Offline Story Mode only|
| Historical SDK |24 preserved C++ exports at original ordinals 1–24|
| Modern SDK |Versioned CE exports140–143, direct modern hashes and strict argument counts|
| Loading |Game-root and non-recursive `ASI` directory; root copy wins duplicate filenames|
| Hot reload |Unsupported|
| Online / anti-cheat bypass |Unsupported|

Exact executable SHA-256 values:

- Legacy: `677e4e355cfbdb13273b1d992407e3c261b3a108dc4dd5c8a0c4c1da651802e5`
- Enhanced: `b48e80f5fc899eb89e5dcc9f3b68e9551cc8dcfac78b2a940b207e569e9987ea`

Historical compatibility does not make undocumented ABI assumptions safe. Plugins remain responsible for exact native signatures, pointer/string validity, bounded work and cooperative yielding. Modern calls require a matching verified contract; there is no raw-hash or historical-data fallback in the runtime. Universal ASI compatibility is not claimed.
