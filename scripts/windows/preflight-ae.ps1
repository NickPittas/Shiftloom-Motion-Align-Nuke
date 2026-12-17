<#
.SYNOPSIS
  Preflight before an AE build/install: free disk space, running builds, running After Effects.
#>
param([string]$BuildDir = '')
. "$PSScriptRoot\_common.ps1"
if (-not $BuildDir) { $BuildDir = Get-ShiftloomDefaultBuildDir }
$drive = (Split-Path -Qualifier $BuildDir).TrimEnd(':')
"FreeGB " + [int]((Get-PSDrive $drive).Free / 1GB)
$b = Get-Process cargo, rustc, cmake, MSBuild, cl, link -ErrorAction SilentlyContinue
"BUILDPROCS " + @($b).Count
"AE " + @(Get-Process AfterFX -ErrorAction SilentlyContinue).Count
