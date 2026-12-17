<#
.SYNOPSIS
  Incremental Release build of the four After Effects plug-ins (configure first with configure-ae.ps1).
.DESCRIPTION
  Builds ShiftloomFrameRepairAE, ShiftloomMotionAlign2AE, ShiftloomRetimeAE and ShiftloomControls. The log is written to
  <BuildDir>\build.log. Output: <BuildDir>\staging\AfterEffects\*.aex. Refuses to start while another build runs.
#>
param(
    [string]$BuildDir = '',
    [int]$Parallel = [Environment]::ProcessorCount
)
. "$PSScriptRoot\_common.ps1"
if (-not $BuildDir) { $BuildDir = Get-ShiftloomDefaultBuildDir }
if (-not (Test-Path (Join-Path $BuildDir 'CMakeCache.txt'))) { throw "Not configured: run scripts\windows\configure-ae.ps1 first ($BuildDir)" }
if (-not (Get-Command cargo.exe -ErrorAction SilentlyContinue)) { $env:PATH = "$env:USERPROFILE\.cargo\bin;$env:PATH" }
Assert-NoOtherBuild
$cmake = Get-ShiftloomCMake
$t = Get-Date
$out = & $cmake --build $BuildDir --config Release --target ShiftloomFrameRepairAE ShiftloomMotionAlign2AE ShiftloomRetimeAE ShiftloomControls --parallel $Parallel -- /p:UseMultiToolTask=true "/p:CL_MPCount=$Parallel" /v:minimal 2>&1
$code = $LASTEXITCODE
$out | Out-File (Join-Path $BuildDir 'build.log')
$out | Select-String -Pattern 'error', 'warning C', '.aex' | Select-Object -Last 25 | ForEach-Object { $_.Line }
"EXIT $code"
"SECONDS " + [int]((Get-Date) - $t).TotalSeconds
if ($code -ne 0) { exit $code }
