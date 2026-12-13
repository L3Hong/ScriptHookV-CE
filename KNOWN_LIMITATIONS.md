# Known limitations

- Only the two documented executable versions and verified graphics profiles are supported. Game or system graphics updates can require a new verified profile; this release does not force unknown interfaces to be admitted.
- Offline Story Mode only. No GTA Online or anti-cheat bypass support.
- Compatibility is established for the tested scope, not every ASI. Multiple plugins can intentionally modify shared game state or contend for the same menu keys.
- The additional Enhanced multi-ASI live test was owner-waived and not performed. The Legacy multi-ASI session's actual exit code was not captured, although the owner reported the session as a manual PASS.
- Script hot reload and unsafe module unloading are unsupported. External callback code must remain valid for its registered lifetime.
- Texture IDs, draw submissions and callback progression alone do not establish visible rendering. Clients must handle rejection, expiry and lifetime rules.
- Independent translation metadata is build-specific and does not provide a general-purpose native database or generated C++ native wrappers.
- External Microsoft/Windows components are prerequisites and are not included. Install the supported x64 Visual C++ Redistributable from Microsoft if required.
