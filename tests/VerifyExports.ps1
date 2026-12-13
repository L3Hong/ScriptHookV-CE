param(
    [Parameter(Mandatory = $true)][string]$Dumpbin,
    [Parameter(Mandatory = $true)][string]$Binary,
    [Parameter(Mandatory = $true)][string]$Manifest,
    [string]$Definition
)
$ErrorActionPreference = 'Stop'
$rows = @(& $Dumpbin /nologo /exports $Binary)
if ($LASTEXITCODE -ne 0) { throw "dumpbin failed for $Binary" }
$exports = @{}
foreach ($row in $rows) {
    # Debug builds append an incremental-link thunk annotation after the name.
    if ($row -match '^\s+(\d+)\s+[0-9A-F]+\s+([0-9A-F]{8})\s+(\S+)(?:\s+=\s+.*)?\s*$') {
        $exports[$Matches[3]] = @{ Ordinal = [int]$Matches[1]; Rva = $Matches[2] }
    }
}
$expected = @(Get-Content -LiteralPath $Manifest | Where-Object { $_ -and -not $_.StartsWith('#') })
if ($exports.Count -ne $expected.Count) { throw "Export count changed: expected $($expected.Count), got $($exports.Count)" }
foreach ($line in $expected) {
    $ordinal, $name = $line -split '\s+', 2
    if (-not $exports.ContainsKey($name) -or $exports[$name].Ordinal -ne [int]$ordinal) {
        throw "Export missing or ordinal changed: $line"
    }
}
if ($Definition) {
    foreach ($line in Get-Content -LiteralPath $Definition) {
        if ($line -match '^\s*(\S+)=(\S+)\s+@\d+') {
            $alias, $target = $Matches[1], $Matches[2]
            if ($exports.ContainsKey($target) -and $exports[$alias].Rva -ne $exports[$target].Rva) {
                throw "Export alias no longer shares its implementation: $alias -> $target"
            }
        }
    }
}
Write-Output "Verified $($exports.Count) export names and ordinals: $Binary"
