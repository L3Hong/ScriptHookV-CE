# Future native-table and runtime-profile updates

Pinned generator implementation: ScriptRipper ec17314097dc8522763c714ff69698fc40cd023f. Commands below are **documented templates**, not commands executed for this release. Use an existing approved generator binary, isolated database/output directories and lawfully held private inputs. They do not authorize changes to the frozen candidate.

## Historical alias export limitation

The update orchestrator propagates historical aliases into NativeAlias. `GetDecisionsForTargetBuild` and `ExportMappings` select production MappingDecision edges; NativeAlias propagation alone does not add historical records to that export. The documented cold example emitted 6,748 records in the single step versus 9,297 after direct launch-to-target correlation. Those are historical experiment counts, not expected counts for every future game or the final RC5.1 tables.

This is recorded as a future maintenance issue. No new generator feature is implemented. Direct independently qualified correlation supplies the missing MappingDecision edges today. If evidence does not qualify, the alias must remain unsupported; 'complete' means the qualified, collision-free supported set, not all historical hashes by assumption.

## Existing command sequence

Run from a directory containing the approved ScriptRipper-CE.dll. PowerShell argument values are explicit placeholders; choose real private paths before running. A continued command uses PowerShell backticks. Abort on every nonzero exit code and review all reports.

```powershell
$db = '<isolated-database>'
$target = '<new-target-build-id>'
$edition = '<legacy-or-enhanced>'
$prior = '<previous-qualified-build-id>'
$launch = 'launch-1.0.335.2-script-layer'
$out = '<new-private-output-directory>'
$priorScripts = '<previous-script-directory>'
$launchScripts = '<verified-launch-script-directory>'
$targetScripts = '<target-script-directory>'

dotnet .\ScriptRipper-CE.dll builds generate-update `
  --db $db --from-build $prior --new-build $target --edition $edition `
  --exe '<target-game-executable>' --analysis-exe '<analysis-executable>' `
  --from-scripts $priorScripts --new-scripts $targetScripts `
  --out-dir $out --no-cache

dotnet .\ScriptRipper-CE.dll natives correlate `
  --db $db --from $launch --to $target `
  --from-scripts $launchScripts --to-scripts $targetScripts

dotnet .\ScriptRipper-CE.dll natives validate `
  --db $db --build $target --out "$out/validate-after-history.json"

dotnet .\ScriptRipper-CE.dll natives analyze-abi `
  --db $db --from $launch --to $target `
  --out "$out/abi-launch-to-target.json"

dotnet .\ScriptRipper-CE.dll natives report `
  --db $db --build $target --out "$out/support-after-history.json"

dotnet .\ScriptRipper-CE.dll natives generate `
  --db $db --build $target --format json --tier production `
  --out "$out/qualified-after-history.json"

dotnet .\ScriptRipper-CE.dll natives generate `
  --db $db --build $target --format scripthookv-ce-bin --tier production `
  --out "$out/NativeTranslation_CE_$target.shce.bin"
```

Prerequisites: the database already contains independently qualified previous and launch evidence with the exact build IDs above. `builds generate-update` does not magically acquire historical executables, licences or scripts. If a historical source build is not present, import/extract and independently qualify it first; do not use an external crossmap as a substitute. This sequence addresses direct launch aliases. Other supported historical epochs or demonstrated compatibility recovery contracts require their own direct correlation/evidence and ABI review; do not infer their coverage from launch alone.

For packed corpora, existing `--from-archive-filter` and `--to-archive-filter` can be supplied to `natives correlate`; the orchestrator uses `--from-archive-filter` and `--new-archive-filter`. Do not confuse these flag names. Do not disable independent evidence channels merely to increase coverage.

After direct correlation and regeneration, review production eligibility/collision/provenance/ABI results and compare the exported qualified set with the supported ASI demand set. Verify the final binary against its exact edition/executable digest using the existing SHCE loader/tests, including wrong-digest rejection. The one-step release manifest and earlier roundtrip describe the pre-correlation output: **they are stale for a regenerated table**. Record a new final hash/record count/validation receipt and reviewed manifest; do not relabel old checks as checks of the new binary. The low-level `natives generate` command emits an ExportResult with SHA/count, not a replacement fully qualified update-release manifest. SHA-256 is integrity, not publisher authentication.

## Which changes require runtime recompilation?

| Change | Runtime recompilation | Reason |
|---|---|---|
| Documentation, packaging, checksums or external ASI key settings | No | No compiled runtime behavior changes |
| New qualified records for an already supported exact executable, same SHCE format and existing ABI adapters | Not inherently | Runtime loads external SHCE; changed payload is still a new candidate requiring verification/approval |
| New executable version, SHA-256, timestamp/image-size admission or build-catalog entry | Yes | BuildCatalog and fingerprint profiles are compiled; a new table alone cannot admit an unknown executable |
| WAIT/dispatch/TLS/global/thread/pool layouts or instruction probes | Yes | Backend/profile offsets and structural contracts are compiled |
| New DXGI/D3D module identity, method RVAs, vtable/caller/receiver attestation not already covered | Yes | Exact interface/profile contracts are compiled; never force admission |
| Native ABI adaptation rule not expressible by existing supported table metadata | Yes | Historical adapter/runtime logic is compiled; mapping identity alone is insufficient |
| Different SHCE format/parser or new exported SDK contract | Yes | Loader/ABI implementation changes require a separate candidate and SDK review |
| A new ASI using already supported native contracts | Runtime: no | The ASI is built separately; compatibility remains its own responsibility |

For a future runtime build, isolate changes, verify profiles offline and request separate live acceptance. Preserve current frozen binaries and do not reuse their acceptance as proof of a new build. No recompilation is requested for current RC5.1 release preparation.
