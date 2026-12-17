<#
.SYNOPSIS
  Copy the built .aex files and the CEP bridge into After Effects and verify hashes.
.DESCRIPTION
  Refuses to run while After Effects (AfterFX) is running. Needs write access to the plug-in folder.
#>
param(
    [string]$RepoPath  = '',
    [string]$BuildDir  = '',
    [string]$PluginDir = 'C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\Shiftloom'
)
. "$PSScriptRoot\_common.ps1"
if (-not $RepoPath) { $RepoPath = Get-ShiftloomRepo }
if (-not $BuildDir) { $BuildDir = Get-ShiftloomDefaultBuildDir }
if (Get-Process AfterFX -ErrorAction SilentlyContinue) { 'AE RUNNING - not installed'; exit 1 }

$stage = Join-Path $BuildDir 'staging\AfterEffects'
$aex = 'ShiftloomMotionAlign2AE.aex', 'ShiftloomFrameRepairAE.aex', 'ShiftloomControls.aex'
$cep = 'C:\Program Files (x86)\Common Files\Adobe\CEP\extensions\com.shiftloom.ae', "$env:APPDATA\Adobe\CEP\extensions\com.shiftloom.ae"
$bridge = Join-Path $RepoPath 'after_effects\cep\host\bridge.jsx'

New-Item -ItemType Directory -Force $PluginDir | Out-Null
foreach ($f in $aex) { Copy-Item (Join-Path $stage $f) (Join-Path $PluginDir $f) -Force }
foreach ($d in $cep) { Copy-Item $bridge (Join-Path $d 'host\bridge.jsx') -Force }
foreach ($f in $aex) {
    $a = (Get-FileHash (Join-Path $stage $f)).Hash; $b = (Get-FileHash (Join-Path $PluginDir $f)).Hash
    "$f $($a.Substring(0,8)) installed-match=$($a -eq $b)"
}
foreach ($d in $cep) {
    $a = (Get-FileHash $bridge).Hash; $b = (Get-FileHash (Join-Path $d 'host\bridge.jsx')).Hash
    "bridge.jsx $d match=$($a -eq $b)"
}
