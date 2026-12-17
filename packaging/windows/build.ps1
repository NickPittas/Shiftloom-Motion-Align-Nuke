# Build in a fresh directory using the tested Windows AE 2026 payload.
param(
    [Parameter(Mandatory=$true)][string]$Output,
    [Parameter(Mandatory=$true)][string]$Extension,
    [Parameter(Mandatory=$true)][string]$FfmpegBuild,
    [string]$Support = "$env:ProgramFiles\Adobe\Adobe After Effects 2026\Support Files",
    [string]$Data = "$env:LOCALAPPDATA\ShiftloomPlugins"
)
$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath $Output) { throw 'Use an unused output path.' }
New-Item -ItemType Directory -Path $Output | Out-Null
$Extension = (Resolve-Path $Extension).Path
$FfmpegBuild = (Resolve-Path $FfmpegBuild).Path
Copy-Item -LiteralPath $Extension -Destination (Join-Path $Output 'Shiftloom.zxp')
Push-Location $Output
try {
    $python = "$Data\cpython\cpython-3.12.9-windows-x86_64-none\python.exe"
    & $python -I "$PSScriptRoot\package.py" packages --support $Support --data $Data --extension $Extension --ffmpeg-build $FfmpegBuild
    if ($LASTEXITCODE) { throw 'Packaging failed' }
    $exe = 'Shiftloom-AE-2026-Online.exe'
    & "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /platform:x64 /target:winexe /reference:System.IO.Compression.FileSystem.dll /reference:System.IO.Compression.dll "/win32manifest:$PSScriptRoot\setup.manifest" /resource:assets.txt,assets.txt /resource:packages/ae2026-effects.zip,ae2026-effects.zip "/out:$exe" "$PSScriptRoot\Installer.cs" "$PSScriptRoot\Wizard.cs"
    if ($LASTEXITCODE) { throw 'Compilation failed' }
    "$((Get-FileHash $exe).Hash.ToLowerInvariant())  $exe" | Set-Content "$exe.sha256" -Encoding ASCII
    $check = 'Shiftloom-AE-Check.exe'
    & "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /platform:x64 /target:winexe /reference:System.IO.Compression.FileSystem.dll /reference:System.IO.Compression.dll /define:CHECK_ONLY /resource:assets.txt,assets.txt "/out:$check" "$PSScriptRoot\Installer.cs" "$PSScriptRoot\Wizard.cs"
    if ($LASTEXITCODE) { throw 'Checker compilation failed' }
    "$((Get-FileHash $check).Hash.ToLowerInvariant())  $check" | Set-Content "$check.sha256" -Encoding ASCII
} finally { Pop-Location }
