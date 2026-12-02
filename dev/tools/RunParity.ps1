# Runs the parity gate (astra-parity) across Luau releases and aggregates the results.
#
# Every release is checked against its own tests/conformance suite (pinned by
# the release's commit in dev/luau-versions.json), compiled by that release's
# luauc from BuildMatrix.ps1. Extra corpora (-Corpus) run on the same tags;
# use them with -Tags tier1 to keep run time reasonable.
param(
    [string]$Tags = 'all',                    # all | tier1 | comma-separated tags
    [string[]]$Corpus = @(),                  # extra corpus directories (name = leaf folder)
    [switch]$SkipConformance,
    [string]$Levels = '0,0;0,1;0,2;1,0;1,1;1,2;2,0;2,1;2,2',
    [int]$Jobs = 4,
    [string]$Parity = "$PSScriptRoot/../../build-main/Release/astra-parity.exe",
    [string]$LuauDirectory = "$PSScriptRoot/../../luau",
    [string]$MatrixDir = "$PSScriptRoot/../../artifacts/matrix",
    [string]$OutDir = "$PSScriptRoot/../../artifacts/parity/$(Get-Date -Format 'yyyyMMdd-HHmmss')",
    [switch]$RequirePass                      # also fail when any gated file mismatches (M5 exit criterion)
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path "$PSScriptRoot/../..").Path
$Parity = (Resolve-Path -LiteralPath $Parity).Path
$LuauDirectory = (Resolve-Path -LiteralPath $LuauDirectory).Path
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$Lock = Get-Content -Raw "$Root/dev/luau-versions.json" | ConvertFrom-Json
$Selected = switch ($Tags) {
    'all' { @($Lock.tags) }
    'tier1' { @($Lock.tags | Where-Object { $_.tier -eq 1 -or $_.tag -eq 'master' }) }
    default { $Names = $Tags -split ','; @($Lock.tags | Where-Object { $Names -contains $_.tag }) }
}

$Work = New-Object System.Collections.Queue
foreach ($Row in $Selected) {
    $Compiler = "$MatrixDir/bin/luauc-$($Row.tag).exe"
    if (-not (Test-Path -LiteralPath $Compiler)) { Write-Warning "no compiler for $($Row.tag); run BuildMatrix.ps1"; continue }
    if (-not $SkipConformance) {
        $Suite = "$Root/artifacts/corpus/luau/$($Row.tag)"
        if (-not (Test-Path -LiteralPath "$Suite/tests/conformance")) {
            New-Item -ItemType Directory -Force -Path $Suite | Out-Null
            & git -C $LuauDirectory archive --format=tar -o "$Suite.tar" $Row.commit tests/conformance
            if ($LASTEXITCODE) { throw "git archive of tests/conformance failed for $($Row.tag)" }
            & tar -x -f "$Suite.tar" -C $Suite
            Remove-Item -LiteralPath "$Suite.tar"
        }
        $Work.Enqueue([pscustomobject]@{ Tag = $Row.tag; Name = 'conformance'; Corpus = "$Suite/tests/conformance"; Compiler = $Compiler })
    }
    foreach ($Extra in $Corpus) {
        $Path = (Resolve-Path -LiteralPath $Extra).Path
        $Work.Enqueue([pscustomobject]@{ Tag = $Row.tag; Name = (Split-Path $Path -Leaf); Corpus = $Path; Compiler = $Compiler })
    }
}

$Running = @()
$Done = @()
while ($Work.Count -or $Running.Count) {
    while ($Work.Count -and $Running.Count -lt $Jobs) {
        $Item = $Work.Dequeue()
        $Out = "$OutDir/$($Item.Name)/$($Item.Tag)"
        New-Item -ItemType Directory -Force -Path $Out | Out-Null
        $Arguments = @('--compiler', "`"$($Item.Compiler)`"", '--corpus', "`"$($Item.Corpus)`"", '--out', "`"$Out`"", '--tag', $Item.Tag, '--levels', "`"$Levels`"", '--jobs', '3')
        $Process = Start-Process -FilePath $Parity -ArgumentList $Arguments -NoNewWindow -PassThru -RedirectStandardOutput "$Out/run.log" -RedirectStandardError "$Out/run.err"
        $null = $Process.Handle
        $Running += [pscustomobject]@{ Item = $Item; Process = $Process; Out = $Out }
    }
    Start-Sleep -Milliseconds 500
    $Still = @()
    foreach ($Job in $Running) {
        if (-not $Job.Process.HasExited) { $Still += $Job; continue }
        $Done += $Job
        Write-Host "$($Job.Item.Name) $($Job.Item.Tag) exit=$($Job.Process.ExitCode)"
    }
    $Running = $Still
}

# One row per (corpus, tag, level).
$Rows = foreach ($Job in $Done) {
    $Summary = "$($Job.Out)/summary.json"
    if (-not (Test-Path -LiteralPath $Summary)) {
        [pscustomobject]@{ corpus = $Job.Item.Name; tag = $Job.Item.Tag; level = 'all'; pass = 0; mismatch = 0; decompile_error = 0; recompile_error = 0; canon_error = 0; not_compilable = 0; metadata = 0; text_equal = 0; note = 'no summary (driver failed)' }
        continue
    }
    $S = Get-Content -Raw -LiteralPath $Summary | ConvertFrom-Json
    foreach ($L in $S.levels) {
        $Get = { param($Name) $Value = $L.$Name; if ($null -eq $Value) { 0 } else { [int]$Value } }
        [pscustomobject]@{
            corpus = $Job.Item.Name; tag = $Job.Item.Tag; level = "O$($L.o)D$($L.d)"
            pass = & $Get 'pass'; mismatch = & $Get 'mismatch'; decompile_error = & $Get 'decompile-error'
            recompile_error = & $Get 'recompile-error'; canon_error = & $Get 'canon-error'; not_compilable = & $Get 'not-compilable'
            metadata = & $Get 'metadata'; text_equal = & $Get 'text_equal'; note = ''
        }
    }
}
$Rows | Export-Csv -NoTypeInformation -LiteralPath "$OutDir/results.csv"
$Pass = ($Rows | Measure-Object pass -Sum).Sum
$Gated = ($Rows | ForEach-Object { $_.pass + $_.mismatch + $_.decompile_error + $_.recompile_error + $_.canon_error } | Measure-Object -Sum).Sum
$Meta = ($Rows | Measure-Object metadata -Sum).Sum
$Broken = @($Rows | Where-Object note).Count
"runs=$($Done.Count) gate_pass=$Pass/$Gated metadata_violations=$Meta driver_failures=$Broken csv=$OutDir/results.csv"
# Metadata in parity output and a crashed driver are always failures; byte
# mismatches fail the run only with -RequirePass while M5 is in progress.
if ($Meta -or $Broken -or ($RequirePass -and $Pass -ne $Gated)) { exit 1 }
