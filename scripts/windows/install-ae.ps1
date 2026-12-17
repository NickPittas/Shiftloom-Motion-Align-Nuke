<#
.SYNOPSIS
  Copy the built .aex files, the CEP bridge and panel, and the worker scripts into After Effects and verify hashes.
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
$aex = 'ShiftloomMotionAlign2AE.aex', 'ShiftloomFrameRepairAE.aex', 'ShiftloomRetimeAE.aex', 'ShiftloomControls.aex'
$cep = 'C:\Program Files (x86)\Common Files\Adobe\CEP\extensions\com.shiftloom.ae', "$env:APPDATA\Adobe\CEP\extensions\com.shiftloom.ae"
$bridge = Join-Path $RepoPath 'after_effects\cep\host\bridge.jsx'
$panel = Join-Path $RepoPath 'after_effects\cep\panel.js'
$index = Join-Path $RepoPath 'after_effects\cep\index.html'
$css = Join-Path $RepoPath 'after_effects\cep\panel.css'
# Worker scripts live in <plug-in folder>\tools (staged there by CMake; vfi_worker.py may not exist yet).
$tools = @()
foreach ($n in 'rife_worker.py', 'vfi_worker.py') {
    $src = @((Join-Path $stage $n), (Join-Path $stage "tools\$n"), (Join-Path $RepoPath "framerepair\$n")) | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($src) { $tools += [pscustomobject]@{ Name = $n; Src = $src } } else { "NOTICE: $n not found (not built or created yet) - skipped" }
}

New-Item -ItemType Directory -Force $PluginDir | Out-Null
foreach ($f in $aex) { Copy-Item (Join-Path $stage $f) (Join-Path $PluginDir $f) -Force }
foreach ($d in $cep) { Copy-Item $bridge (Join-Path $d 'host\bridge.jsx') -Force; Copy-Item $panel (Join-Path $d 'panel.js') -Force; Copy-Item $index (Join-Path $d 'index.html') -Force; Copy-Item $css (Join-Path $d 'panel.css') -Force }
New-Item -ItemType Directory -Force (Join-Path $PluginDir 'tools') | Out-Null
foreach ($t in $tools) { Copy-Item $t.Src (Join-Path $PluginDir $t.Name) -Force; Copy-Item $t.Src (Join-Path $PluginDir "tools\$($t.Name)") -Force }
foreach ($f in $aex) {
    $a = (Get-FileHash (Join-Path $stage $f)).Hash; $b = (Get-FileHash (Join-Path $PluginDir $f)).Hash
    "$f $($a.Substring(0,8)) installed-match=$($a -eq $b)"
}
foreach ($d in $cep) {
    $a = (Get-FileHash $bridge).Hash; $b = (Get-FileHash (Join-Path $d 'host\bridge.jsx')).Hash
    "bridge.jsx $d match=$($a -eq $b)"
    $a = (Get-FileHash $panel).Hash; $b = (Get-FileHash (Join-Path $d 'panel.js')).Hash
    "panel.js $d match=$($a -eq $b)"
    $a = (Get-FileHash $index).Hash; $b = (Get-FileHash (Join-Path $d 'index.html')).Hash
    "index.html $d match=$($a -eq $b)"
    $a = (Get-FileHash $css).Hash; $b = (Get-FileHash (Join-Path $d 'panel.css')).Hash
    "panel.css $d match=$($a -eq $b)"
}
foreach ($t in $tools) {
    $a = (Get-FileHash $t.Src).Hash
    $b = (Get-FileHash (Join-Path $PluginDir $t.Name)).Hash
    "$($t.Name) $($a.Substring(0,8)) installed-match=$($a -eq $b)"
    $b = (Get-FileHash (Join-Path $PluginDir "tools\$($t.Name)")).Hash
    "tools\$($t.Name) $($a.Substring(0,8)) installed-match=$($a -eq $b)"
}
