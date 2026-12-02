# Writes dev/luau-versions.json: every released Luau tag, its commit, the bytecode and
# type versions it reads and emits, and the opcode/constant layout its headers define.
# Identical layouts are stored once and referenced by id, so the file shows exactly
# where the instruction set changed. The tier-1 tags (first and last tag of every
# distinct bytecode/type/layout combination, plus the newest tag) run on every PR.
param(
    [string]$LuauDirectory = "$PSScriptRoot/../../luau",
    [string]$Output = "$PSScriptRoot/../luau-versions.json",
    [switch]$IncludeMaster
)
$ErrorActionPreference = 'Stop'
$LuauDirectory = (Resolve-Path -LiteralPath $LuauDirectory).Path

function Invoke-Git { & git -C $LuauDirectory @args; if ($LASTEXITCODE) { throw "git $args failed" } }
function Get-Blob([string]$Ref, [string]$Path) {
    # ls-tree first: `git show` on a missing path writes to stderr, which Windows PowerShell turns into an error.
    $Exists = & git -C $LuauDirectory ls-tree --name-only $Ref -- $Path
    if (-not $Exists) { return $null }
    $Text = & git -C $LuauDirectory show "${Ref}:$Path"
    if ($LASTEXITCODE) { return $null }
    return ($Text -join "`n")
}
function Get-EnumBody([string]$Text, [string]$Name) {
    $Match = [regex]::Match($Text, "enum\s+$Name\s*\{(.*?)\n\};", 'Singleline')
    if (-not $Match.Success) { return $null }
    # Drop comments so names inside them are not mistaken for entries.
    $Body = [regex]::Replace($Match.Groups[1].Value, '/\*.*?\*/', '', 'Singleline')
    return [regex]::Replace($Body, '//[^\n]*', '')
}
function Get-Names([string]$Body, [string]$Prefix) {
    if (-not $Body) { return @() }
    return @([regex]::Matches($Body, "\b($Prefix[A-Za-z0-9_]+)\b") | ForEach-Object { $_.Groups[1].Value } |
        Where-Object { $_ -notmatch '__COUNT$' } | Select-Object -Unique)
}
function Get-Value([string]$Body, [string]$Name) {
    $Match = [regex]::Match($Body, "\b$Name\s*=\s*(\d+)")
    if ($Match.Success) { return [int]$Match.Groups[1].Value }
    return $null
}
# Case labels of a `switch` that returns a non-default value, e.g. getOpLength's 2-word ops.
function Get-Cases([string]$Text, [string]$Function) {
    if (-not $Text) { return $null }
    $Match = [regex]::Match($Text, "\b$Function\s*\(\s*LuauOpcode\s+\w+\s*\)\s*\{(.*?)\n\}", 'Singleline')
    if (-not $Match.Success) { return $null }
    $Body = $Match.Groups[1].Value
    $Group = [regex]::Match($Body, '((?:\s*case\s+LOP_\w+\s*:)+)\s*return\s+(2|true)\s*;', 'Singleline')
    if (-not $Group.Success) { return @() }
    return @([regex]::Matches($Group.Groups[1].Value, 'LOP_\w+') | ForEach-Object { $_.Value })
}

$Tags = @(Invoke-Git tag --list | Where-Object { $_ -match '^\d+\.\d+$' } | Sort-Object { [version]$_ })
$Refs = @($Tags | ForEach-Object { [pscustomobject]@{ Name = $_; Ref = $_ } })
if ($IncludeMaster) { $Refs += [pscustomobject]@{ Name = 'master'; Ref = 'origin/master' } }

$Layouts = [ordered]@{}
$LayoutIds = @{}
$Rows = @()
foreach ($Item in $Refs) {
    $Commit = (Invoke-Git rev-list -n 1 $Item.Ref).Trim()
    $Date = (Invoke-Git log -1 --format=%cs $Commit).Trim()
    $HeaderPath = @('Common/include/Luau/Bytecode.h', 'Compiler/include/Luau/Bytecode.h') |
        Where-Object { Get-Blob $Commit $_ } | Select-Object -First 1
    if (-not $HeaderPath) { throw "No Bytecode.h at $($Item.Name)" }
    $Header = Get-Blob $Commit $HeaderPath
    $Utils = Get-Blob $Commit 'Common/include/Luau/BytecodeUtils.h'
    $Builder = Get-Blob $Commit 'Compiler/src/BytecodeBuilder.cpp'
    $HelperSource = if ($Utils) { $Utils } else { $Builder }

    $Tag = Get-EnumBody $Header 'LuauBytecodeTag'
    $Layout = [ordered]@{
        opcodes   = Get-Names (Get-EnumBody $Header 'LuauOpcode') 'LOP_'
        constants = Get-Names $Tag 'LBC_CONSTANT_'
        captures  = Get-Names (Get-EnumBody $Header 'LuauCaptureType') 'LCT_'
        aux       = Get-Cases $HelperSource 'getOpLength'
        jumpD     = Get-Cases $HelperSource 'isJumpD'
        fastCall  = Get-Cases $HelperSource 'isFastCall'
    }
    $Key = ($Layout | ConvertTo-Json -Compress -Depth 4)
    if (-not $LayoutIds.ContainsKey($Key)) {
        $Id = "L$($LayoutIds.Count + 1)"
        $LayoutIds[$Key] = $Id
        $Layouts[$Id] = $Layout
    }
    $Single = Get-Value $Tag 'LBC_VERSION'
    $Rows += [ordered]@{
        tag            = $Item.Name
        commit         = $Commit
        date           = $Date
        header         = $HeaderPath
        bytecodeMin    = if ($null -ne (Get-Value $Tag 'LBC_VERSION_MIN')) { Get-Value $Tag 'LBC_VERSION_MIN' } else { $Single }
        bytecodeMax    = if ($null -ne (Get-Value $Tag 'LBC_VERSION_MAX')) { Get-Value $Tag 'LBC_VERSION_MAX' } else { $Single }
        bytecodeTarget = if ($null -ne (Get-Value $Tag 'LBC_VERSION_TARGET')) { Get-Value $Tag 'LBC_VERSION_TARGET' } else { $Single }
        classes        = Get-Value $Tag 'LBC_VERSION_CLASSES'
        typesMin       = if ($null -ne (Get-Value $Tag 'LBC_TYPE_VERSION_MIN')) { Get-Value $Tag 'LBC_TYPE_VERSION_MIN' } else { Get-Value $Tag 'LBC_TYPE_VERSION' }
        typesMax       = if ($null -ne (Get-Value $Tag 'LBC_TYPE_VERSION_MAX')) { Get-Value $Tag 'LBC_TYPE_VERSION_MAX' } else { Get-Value $Tag 'LBC_TYPE_VERSION' }
        layout         = $LayoutIds[$Key]
        tier           = 2
    }
}

# Tier 1: first and last tag of every (bytecode range, type range, layout) run, plus the newest.
$Released = @($Rows | Where-Object { $_.tag -ne 'master' })
for ($I = 0; $I -lt $Released.Count; ++$I) {
    $Signature = { param($R) "$($R.bytecodeMin)-$($R.bytecodeMax)-$($R.bytecodeTarget)-$($R.typesMin)-$($R.typesMax)-$($R.layout)" }
    $Current = & $Signature $Released[$I]
    $Previous = if ($I -gt 0) { & $Signature $Released[$I - 1] } else { $null }
    $Next = if ($I + 1 -lt $Released.Count) { & $Signature $Released[$I + 1] } else { $null }
    if ($Current -ne $Previous -or $Current -ne $Next) { $Released[$I].tier = 1 }
}
if ($Released.Count) { $Released[-1].tier = 1 }

$Document = [ordered]@{
    generated = (Get-Date -Format 'yyyy-MM-dd')
    source    = 'https://github.com/luau-lang/luau'
    tags      = $Rows
    layouts   = $Layouts
}
$Document | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $Output -Encoding utf8

# The same layouts as C++ data for dev/tests/SpecTests.cpp, which checks
# src/bytecode/Spec.hpp against every release without needing Luau sources.
function Format-List($Names) {
    if ($null -eq $Names) { return 'std::nullopt' }
    return 'std::vector<std::string>{' + ((@($Names) | ForEach-Object { "`"$_`"" }) -join ', ') + '}'
}
$Inc = @('// Generated by dev/tools/ListLuauVersions.ps1 from dev/luau-versions.json. Do not edit.', '// clang-format off')
foreach ($Id in $Layouts.Keys) {
    $Members = @($Rows | Where-Object { $_.layout -eq $Id -and $_.tag -ne 'master' })
    if (-not $Members.Count) { $Members = @($Rows | Where-Object { $_.layout -eq $Id }) }
    $MaxVersion = ($Members | ForEach-Object { $_.bytecodeMax } | Measure-Object -Maximum).Maximum
    $L = $Layouts[$Id]
    $Inc += "{`"$Id`", `"$($Members[0].tag)`", `"$($Members[-1].tag)`", $MaxVersion, $(Format-List $L.opcodes), $(Format-List $L.constants), $(Format-List $L.aux), $(Format-List $L.jumpD), $(Format-List $L.fastCall)},"
}
$Inc += '// clang-format on'
$Inc -join "`n" | Set-Content -LiteralPath "$PSScriptRoot/../tests/LuauLayouts.inc" -Encoding ascii
"tags=$($Rows.Count) layouts=$($Layouts.Count) tier1=$(@($Rows | Where-Object { $_.tier -eq 1 }).Count)"
