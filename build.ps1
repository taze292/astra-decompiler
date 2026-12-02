param([switch]$Test, [string]$Configuration = 'Release', [string]$LuauDirectory = '', [string]$BuildDirectory = '')
$ErrorActionPreference = 'Stop'
$ProjectRoot = $PSScriptRoot
if (-not $BuildDirectory) { $BuildDirectory = "$ProjectRoot/build" }
$BuildDirectory = [System.IO.Path]::GetFullPath($BuildDirectory)
# A build directory copied from another checkout keeps that checkout's paths; CMake then refuses to configure.
$Cache = Join-Path $BuildDirectory 'CMakeCache.txt'
if (Test-Path -LiteralPath $Cache) {
    $Line = Select-String -LiteralPath $Cache -Pattern '^CMAKE_CACHEFILE_DIR:INTERNAL=(.*)$' | Select-Object -First 1
    if ($Line -and [System.IO.Path]::GetFullPath($Line.Matches[0].Groups[1].Value) -ne $BuildDirectory.TrimEnd('\', '/')) {
        throw "$Cache was created for $($Line.Matches[0].Groups[1].Value). Delete that build directory or pass -BuildDirectory."
    }
}
$CMakeCommand = Get-Command cmake -ErrorAction SilentlyContinue
$CMakePath = if ($CMakeCommand) { $CMakeCommand.Source } else {
    $Candidates = @(
        'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    )
    $Candidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
}
if (-not $CMakePath) { throw 'CMake was not found. Install CMake or use a Visual Studio developer shell.' }
# No -G: CMake picks the newest Visual Studio, and an existing build directory keeps its own.
$ConfigureArguments = @('-S', $ProjectRoot, '-B', $BuildDirectory, '-T', 'ClangCL', '-A', 'x64')
if ($LuauDirectory) { $ConfigureArguments += "-DASTRA_LUAU_DIR=$LuauDirectory" }
& $CMakePath @ConfigureArguments
if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
& $CMakePath --build $BuildDirectory --config $Configuration --parallel 8
if ($LASTEXITCODE) { throw 'Build failed.' }
if ($Test) {
    & "$([System.IO.Path]::GetDirectoryName($CMakePath))/ctest.exe" --test-dir $BuildDirectory -C $Configuration --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed.' }
}
