<#
.SYNOPSIS
    Assemble the Nexus Mods release archive (dist\Printscreen.7z).

.DESCRIPTION
    Builds a Mod Organizer / Vortex compatible archive from:
      - the compiled SKSE plugin (build\bin\Printscreen.dll by default)
      - compiled Papyrus scripts   (Papyrus Scripts\Compiled\*.pex)
      - Papyrus sources            (Papyrus Scripts\*.psc -> Scripts\Source)
      - the mod payload            (mod\ : esp, Interface textures, JSON defaults, docs)
      - license files              (LICENSE, LICENSE-CommonLibSSE-NG-EXCEPTIONS.md, LICENSES.md)
      - SOURCE.txt                 (generated: where the Corresponding Source lives)

    The license files and SOURCE.txt are what GPL-3.0 section 6 requires to
    accompany the binary. Do not remove them from the archive.

    Checks made before packaging:
      - CMakeLists.txt project(VERSION) and vcpkg.json version-string agree
      - the DLL's ProductVersion resource matches that version (catches a DLL
        built before the last version bump)
      - every .psc has a .pex that is not older than it
      - LICENSES.md has a notice for every linked vcpkg port (warning only)
      - tag v<version> exists on -Ref (warning only)

.PARAMETER Dll
    Path to Printscreen.dll. Defaults to build\bin\Printscreen.dll.

.PARAMETER OutDir
    Output directory. Defaults to dist\ under the repository root.

.PARAMETER Ref
    Git ref that the DLL was built from, recorded in SOURCE.txt. Defaults to HEAD.

.PARAMETER BuildDir
    CMake build directory, used to read the installed vcpkg ports. Defaults to build\.

.PARAMETER AllowStale
    Package even if a compiled .pex is older than its .psc (warns instead of failing).

.PARAMETER AllowVersionMismatch
    Package even if the DLL's version resource does not match the project version.

.EXAMPLE
    .\tools\Package-Mod.ps1
    .\tools\Package-Mod.ps1 -Dll C:\path\to\Printscreen.dll -Ref v5.5.0
#>
[CmdletBinding()]
param(
    [string]$Dll,
    [string]$OutDir,
    [string]$Ref = "HEAD",
    [string]$BuildDir,
    [switch]$AllowStale,
    [switch]$AllowVersionMismatch
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $Dll)      { $Dll      = Join-Path $RepoRoot "build\bin\Printscreen.dll" }
if (-not $OutDir)   { $OutDir   = Join-Path $RepoRoot "dist" }
if (-not $BuildDir) { $BuildDir = Join-Path $RepoRoot "build" }

. (Join-Path $PSScriptRoot "Common.ps1")

$SevenZip = Find-SevenZip
$Version  = Get-ProjectVersion $RepoRoot
$Git      = Get-GitReleaseInfo -RepoRoot $RepoRoot -Ref $Ref -Version $Version
$Commit   = $Git.Commit
Write-GitReleaseWarnings -Info $Git -Ref $Ref

# --- Inputs -----------------------------------------------------------------
if (-not (Test-Path $Dll)) { throw "DLL not found: $Dll  (build first, or pass -Dll)" }
$Dll = (Resolve-Path $Dll).Path

# The DLL's version resource is generated from project(VERSION), so it tells
# us whether this DLL was built from the current version.
$DllVersion = ([System.Diagnostics.FileVersionInfo]::GetVersionInfo($Dll).ProductVersion)
if ($DllVersion) { $DllVersion = $DllVersion.Trim() }
if ($DllVersion -ne $Version) {
    $msg = "Printscreen.dll ProductVersion is '$DllVersion' but the project version is $Version. Rebuild the DLL (cmake --build --preset release)."
    if ($AllowVersionMismatch) { Write-Warning $msg } else { throw "$msg  (Pass -AllowVersionMismatch to package anyway.)" }
}

$PapyrusDir  = Join-Path $RepoRoot "Papyrus Scripts"
$CompiledDir = Join-Path $PapyrusDir "Compiled"
$PscFiles    = @(Get-ChildItem -Path $PapyrusDir -Filter *.psc -File)
if ($PscFiles.Count -eq 0) { throw "No .psc files found in $PapyrusDir" }

# Map each .psc to its .pex. The compiler names the .pex after the Scriptname
# line, so the case can differ from the .psc file name (Windows does not care,
# but the real name is kept in the archive).
$PexFor = @{}
$MissingPex = @()
foreach ($psc in $PscFiles) {
    # Enumerating the folder (rather than Get-Item) returns the on-disk case.
    $pex = Get-ChildItem -LiteralPath $CompiledDir -File -ErrorAction SilentlyContinue |
           Where-Object { $_.Name -ieq ($psc.BaseName + ".pex") } | Select-Object -First 1
    if ($pex) { $PexFor[$psc.FullName] = $pex }
    else { $MissingPex += $psc.BaseName }
}
if ($MissingPex.Count -gt 0) {
    throw "Compiled .pex missing for: $($MissingPex -join ', ').  Run .\tools\Compile-Papyrus.ps1 first (see BUILD.md)."
}
$StalePex = @()
foreach ($psc in $PscFiles) {
    if ($PexFor[$psc.FullName].LastWriteTime -lt $psc.LastWriteTime) { $StalePex += $psc.BaseName }
}
if ($StalePex.Count -gt 0) {
    $msg = "Compiled .pex is older than its .psc for: $($StalePex -join ', ').  Run .\tools\Compile-Papyrus.ps1 first."
    if ($AllowStale) { Write-Warning $msg } else { throw "$msg  (Pass -AllowStale to package anyway.)" }
}

# Extra .pex files in Compiled\ with no matching .psc (renamed or deleted
# scripts) are not packaged; say so, so a stale script is never shipped silently.
$KnownPex = @($PexFor.Values | ForEach-Object { $_.Name.ToLowerInvariant() })
$OrphanPex = @(Get-ChildItem -Path $CompiledDir -Filter *.pex -File | Where-Object { $KnownPex -notcontains $_.Name.ToLowerInvariant() })
if ($OrphanPex.Count -gt 0) {
    Write-Warning "Not packaging .pex with no matching .psc: $(($OrphanPex | Select-Object -ExpandProperty Name) -join ', ')"
}

$LicenseFiles = @("LICENSE", "LICENSE-CommonLibSSE-NG-EXCEPTIONS.md", "LICENSES.md")
foreach ($f in $LicenseFiles) {
    if (-not (Test-Path (Join-Path $RepoRoot $f))) { throw "Required license file missing: $f" }
}

# Linked third-party code must have its notice in LICENSES.md.
$InstalledPorts = @{}
try { $InstalledPorts = Get-InstalledVcpkgPorts -BuildDir $BuildDir } catch { Write-Warning $_.Exception.Message }
if ($InstalledPorts.Count -gt 0) {
    $LicenseGaps = @(Get-LicenseGaps -RepoRoot $RepoRoot -Ports @($InstalledPorts.Keys))
    if ($LicenseGaps.Count -gt 0) {
        Write-Warning "LICENSES.md has no section for: $($LicenseGaps -join ', '). Add their license notices before publishing this release."
    }
}

# --- Stage ------------------------------------------------------------------
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$Stage = Join-Path $OutDir "stage-mod"
if (Test-Path $Stage) { Remove-Item -LiteralPath $Stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Stage | Out-Null

# mod payload (esp, Interface, SKSE\Plugins\StorageUtilData, Documentation)
$ModDir = Join-Path $RepoRoot "mod"
if (-not (Test-Path $ModDir)) { throw "mod\ payload directory not found" }
Copy-Tree -Source $ModDir -Destination $Stage -ExcludeDirs @("__pycache__") -ExcludeFiles @("*.py", "*.pyc", "*.bak")

# plugin
$PluginDir = Join-Path $Stage "SKSE\Plugins"
New-Item -ItemType Directory -Force -Path $PluginDir | Out-Null
Copy-Item -LiteralPath $Dll -Destination (Join-Path $PluginDir "Printscreen.dll")

# scripts
$ScriptsDir = Join-Path $Stage "Scripts"
$SourceDir  = Join-Path $ScriptsDir "Source"
New-Item -ItemType Directory -Force -Path $SourceDir | Out-Null
foreach ($psc in $PscFiles) {
    Copy-Item -LiteralPath $psc.FullName -Destination $SourceDir
    $pex = $PexFor[$psc.FullName]
    Copy-Item -LiteralPath $pex.FullName -Destination (Join-Path $ScriptsDir $pex.Name)
}

# licenses
foreach ($f in $LicenseFiles) {
    Copy-Item -LiteralPath (Join-Path $RepoRoot $f) -Destination $Stage
}

# SOURCE.txt
$SourceTxt = @"
PrintScreen V5 $Version -- Corresponding Source
================================================

Printscreen.dll in this archive is free software licensed under the
GNU General Public License v3.0 or later. See LICENSE, LICENSES.md and
LICENSE-CommonLibSSE-NG-EXCEPTIONS.md in this archive.

Source code for this exact build:

  Repository : https://github.com/Bill-Lea/Printscreenv5
  Tag        : $($Git.Tag)
  Commit     : $Commit

A self-contained bundle of this repository plus the source of every
statically linked dependency (CommonLibSSE-NG, hde64, OpenCV 4 and all
other vcpkg ports) is attached to the matching GitHub Release as

  Printscreen-$Version-corresponding-source.7z

Build instructions are in BUILD.md inside the repository and the bundle.
"@
Set-Content -LiteralPath (Join-Path $Stage "SOURCE.txt") -Value $SourceTxt -Encoding UTF8

# --- Archive ----------------------------------------------------------------
$Archive = Join-Path $OutDir "Printscreen.7z"
if (Test-Path $Archive) { Remove-Item -LiteralPath $Archive -Force }
Push-Location $Stage
try {
    & $SevenZip a -t7z -mx=9 -ms=on $Archive * | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "7z failed with exit code $LASTEXITCODE" }
} finally { Pop-Location }
Remove-Item -LiteralPath $Stage -Recurse -Force

Write-Host ""
Write-Host "Created $Archive" -ForegroundColor Green
Write-Host "  version $Version, commit $Commit" -ForegroundColor Green
& $SevenZip l -slt $Archive | Select-String -Pattern '^Path = ' | Select-Object -Skip 1 | ForEach-Object { $_.Line.Substring(7) } | Sort-Object | ForEach-Object { Write-Host "  $_" }
