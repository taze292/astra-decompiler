# Builds the Windows release: astra.exe, Start.bat, Tools.bat with AstraTools.ps1, and the minified bridge, zipped.
param([string]$Version = '', [string]$Python = 'python')
$ErrorActionPreference = 'Stop'
$Project = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$Declared = (Select-String -LiteralPath (Join-Path $Project 'CMakeLists.txt') -Pattern 'project\(AstraDecompiler VERSION ([\d.]+)').Matches[0].Groups[1].Value
if (-not $Version) { $Version = $Declared }
if ($Version -ne $Declared) { throw "CMakeLists.txt declares $Declared, not $Version." }

# A static C++ runtime lets astra.exe run without the Visual C++ redistributable.
# The decompiler needs no Luau checkout, so the release build never links one.
$Build = Join-Path $Project 'artifacts/release-build'
cmake -S $Project -B $Build -T ClangCL -A x64 `
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DASTRA_LUAU_DIR=$Build/no-luau" | Out-Null
if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
cmake --build $Build --config Release --target astra --parallel 8 | Out-Null
if ($LASTEXITCODE) { throw 'Build failed.' }

$Output = Join-Path $Project "artifacts/releases/v$Version"
$Package = Join-Path $Output 'package'
if (Test-Path -LiteralPath $Package) { Remove-Item -LiteralPath $Package -Recurse -Force }
New-Item -ItemType Directory -Path $Package -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $Build 'Release/astra.exe') -Destination $Package
& $Python -I (Join-Path $PSScriptRoot 'MinifyLuau.py') (Join-Path $Project 'tools/Decompile.luau') -o (Join-Path $Package 'Decompile.luau')
if ($LASTEXITCODE) { throw 'Minifying the bridge failed.' }
# --own-window moves the server out of Windows Terminal into a window that can hide to
# the tray; pause only when it fails, so a successful start closes this window.
[IO.File]::WriteAllText((Join-Path $Package 'Start.bat'), "@echo off`r`n`"%~dp0astra.exe`" --serve --own-window || pause`r`n")
Copy-Item -LiteralPath (Join-Path $Project 'tools/AstraTools.ps1') -Destination $Package
[IO.File]::WriteAllText((Join-Path $Package 'Tools.bat'), "@echo off`r`npowershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0AstraTools.ps1`"`r`n")

$Archive = Join-Path $Output "Astra-v$Version.zip"
Compress-Archive -Path (Join-Path $Package '*') -DestinationPath $Archive -Force
Write-Output $Archive
