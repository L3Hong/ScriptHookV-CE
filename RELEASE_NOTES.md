# ScriptHookV CE RC5.1 release notes

Source revision: `ce76713d9031f3ebd0789b049173a25ac09b5a5e`.

Supported only on Legacy 1.0.3889.0 and Enhanced 1.0.1158.16, Windows x64, offline Story Mode. The release ships the exact accepted runtime and loader; no production rebuild was performed for packaging.

## Acceptance coverage

| Test | Result |
|---|---|
| Legacy functionality, graphics, textures, responsiveness |Owner-confirmed PASS|
| Enhanced functionality, graphics, textures, responsiveness |Owner-confirmed PASS|
| Both single-trainer sessions: actual exit code and rollback |Exit 0 captured; rollback verified|
| Legacy three-ASI session |Owner-confirmed manual PASS; all three ASIs loaded in the runtime log|
| Legacy three-ASI actual process exit code |Not captured: the external observer expired before that session began|
| Enhanced additional multi-ASI live test |Owner-approved waiver; NOT RUN|

Manual acceptance and machine observations are distinct. Missing exit telemetry is not reported as exit 0, and a waived test is not reported as a completed test. No universal compatibility or measured FPS claim is made. The owner approved release preparation on this coverage; no additional live testing is planned for these frozen binaries.

## Packages

Use the edition-specific runtime ZIP for a simple installation, the Full ZIP for both layouts plus SDK, or the standalone SDK ZIP for development. Source is provided as a clean snapshot without repository history. Test trainers and proprietary dependencies are not bundled. Verify the accompanying SHA-256 checksums.

Publication, tags and repository updates require final approval. These prepared assets do not themselves publish a release.
