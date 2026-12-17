# Shared defaults for the Windows After Effects scripts (dot-sourced; not run directly).
$ErrorActionPreference = 'Stop'

function Get-ShiftloomRepo { (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path }

# Default out-of-repo build directory (override with -BuildDir). Source and build output never share a folder.
function Get-ShiftloomDefaultBuildDir { Join-Path $env:LOCALAPPDATA 'shiftloom-ma-build\ae-out' }

# CMake: the one bundled with Visual Studio 2022 Build Tools / Community, else cmake.exe on PATH.
function Get-ShiftloomCMake {
    $roots = @("${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022", "$env:ProgramFiles\Microsoft Visual Studio\2022")
    foreach ($r in $roots) {
        foreach ($ed in 'BuildTools', 'Community', 'Professional', 'Enterprise') {
            $c = Join-Path $r "$ed\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
            if (Test-Path $c) { return $c }
        }
    }
    $p = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($p) { return $p.Source }
    throw 'cmake.exe not found (install Visual Studio 2022 Build Tools with the C++ CMake tools).'
}

# Any other build running on this machine? (one build at a time)
function Assert-NoOtherBuild {
    $b = Get-Process cargo, rustc, cmake, MSBuild, cl, link -ErrorAction SilentlyContinue
    if ($b) { throw "Another build is running: $(($b | ForEach-Object { $_.ProcessName }) -join ', '). Not starting." }
}
