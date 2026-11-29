<#
.SYNOPSIS
    Compile the Papyrus scripts into "Papyrus Scripts\Compiled".

.DESCRIPTION
    Runs the Creation Kit PapyrusCompiler.exe on every .psc in "Papyrus Scripts"
    (or the ones named with -Scripts), one file at a time so a failure in one
    script does not hide the result of the others.

    Import path, in this order (first match wins in Papyrus):
      1. Papyrus Scripts\                  this project
      2. SKSE script sources               (Input.psc, UI.psc, StringUtil.psc ...)
      3. SkyUI SDK script sources          (SKI_ConfigBase.psc, for the MCM)
      4. Vanilla Creation Kit sources      (Data\Source\Scripts, holds TESV_Papyrus_Flags.flg)
      5. anything passed with -ExtraImports

    SKSE and the vanilla sources are found under the Skyrim install. The SkyUI
    SDK is not part of the game install: pass -SkyUISdk, or set the SKYUI_SDK
    environment variable, to the folder that contains SKI_ConfigBase.psc.

    The project version (CMakeLists.txt project(VERSION), which must match
    vcpkg.json) is shown and recorded in the log.

    The full compiler output is written to "Papyrus Scripts\Compiled\CompileLog.txt".
    The script exits with code 1 if any script fails.

.PARAMETER SkyrimDir
    Skyrim Special Edition install folder. Default: read from the registry,
    then C:\Steam\steamapps\common\Skyrim Special Edition, then the default
    Steam library.

.PARAMETER SkyUISdk
    Folder containing SKI_ConfigBase.psc. Default: $env:SKYUI_SDK, then
    C:\Modding\MO2\mods\SkyUI_SDK\Scripts\Source, then the Skyrim script
    source folders.

.PARAMETER ExtraImports
    Additional import folders, appended after the standard ones.

.PARAMETER Scripts
    Script names to compile (with or without .psc). Default: all of them.

.PARAMETER Optimize
    Pass -optimize to the compiler.

.EXAMPLE
    .\tools\Compile-Papyrus.ps1 -SkyUISdk "C:\Modding\MO2\mods\SkyUI_SDK\Scripts\Source"

.EXAMPLE
    $env:SKYUI_SDK = "C:\Modding\MO2\mods\SkyUI_SDK\Scripts\Source"
    .\tools\Compile-Papyrus.ps1 -Scripts Printscreen_MainQuest_Script, Printscreen_ME_script
#>
[CmdletBinding()]
param(
    [string]$SkyrimDir,
    [string]$SkyUISdk,
    [string[]]$ExtraImports = @(),
    [string[]]$Scripts = @(),
    [switch]$Optimize
)

$ErrorActionPreference = "Stop"
$RepoRoot    = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$PapyrusDir  = Join-Path $RepoRoot "Papyrus Scripts"
$CompiledDir = Join-Path $PapyrusDir "Compiled"
$LogFile     = Join-Path $CompiledDir "CompileLog.txt"
$FlagsName   = "TESV_Papyrus_Flags.flg"

. (Join-Path $PSScriptRoot "Common.ps1")
$Version = Get-ProjectVersion $RepoRoot

# --- Locate Skyrim ----------------------------------------------------------
function Find-SkyrimDir {
    $candidates = @()
    foreach ($key in @("HKLM:\SOFTWARE\WOW6432Node\Bethesda Softworks\Skyrim Special Edition",
                       "HKLM:\SOFTWARE\Bethesda Softworks\Skyrim Special Edition")) {
        try {
            $p = (Get-ItemProperty -LiteralPath $key -Name "installed path" -ErrorAction Stop).'installed path'
            if ($p) { $candidates += $p }
        } catch { }
    }
    $candidates += "C:\Steam\steamapps\common\Skyrim Special Edition"
    $candidates += "${env:ProgramFiles(x86)}\Steam\steamapps\common\Skyrim Special Edition"
    foreach ($c in $candidates) {
        if ($c -and (Test-Path (Join-Path $c "Papyrus Compiler\PapyrusCompiler.exe"))) { return (Resolve-Path $c).Path }
    }
    return $null
}

if (-not $SkyrimDir) { $SkyrimDir = Find-SkyrimDir }
if (-not $SkyrimDir) { throw "Skyrim Special Edition with the Creation Kit Papyrus compiler not found. Pass -SkyrimDir." }

$Compiler = Join-Path $SkyrimDir "Papyrus Compiler\PapyrusCompiler.exe"
if (-not (Test-Path $Compiler)) { throw "PapyrusCompiler.exe not found at $Compiler (install the Creation Kit)." }

# Folders that may hold script sources. SKSE installs to Data\Scripts\Source;
# the Creation Kit unpacks vanilla sources to Data\Source\Scripts.
$DataScriptsSource = Join-Path $SkyrimDir "Data\Scripts\Source"
$DataSourceScripts = Join-Path $SkyrimDir "Data\Source\Scripts"

function Find-DirWith {
    param([string[]]$Dirs, [string[]]$Files)
    foreach ($d in $Dirs) {
        if (-not $d -or -not (Test-Path $d)) { continue }
        $ok = $true
        foreach ($f in $Files) { if (-not (Test-Path (Join-Path $d $f))) { $ok = $false; break } }
        if ($ok) { return (Resolve-Path $d).Path }
    }
    return $null
}

$Problems = @()

$SkseDir = Find-DirWith -Dirs @($DataScriptsSource, $DataSourceScripts) -Files @("Input.psc", "UI.psc", "StringUtil.psc")
if (-not $SkseDir) { $Problems += "SKSE script sources (Input.psc, UI.psc, StringUtil.psc) not found in $DataScriptsSource or $DataSourceScripts -- install the SKSE scripts." }

$VanillaDir = Find-DirWith -Dirs @($DataSourceScripts, $DataScriptsSource) -Files @("Actor.psc", $FlagsName)
if (-not $VanillaDir) { $Problems += "Vanilla script sources and $FlagsName not found in $DataSourceScripts -- unpack Scripts.zip from the Creation Kit." }

$SkyUICandidates = @()
if ($SkyUISdk)      { $SkyUICandidates += $SkyUISdk; $SkyUICandidates += (Join-Path $SkyUISdk "Scripts\Source") }
if ($env:SKYUI_SDK) { $SkyUICandidates += $env:SKYUI_SDK; $SkyUICandidates += (Join-Path $env:SKYUI_SDK "Scripts\Source") }
$SkyUICandidates += "C:\Modding\MO2\mods\SkyUI_SDK\Scripts\Source"
$SkyUICandidates += @($DataScriptsSource, $DataSourceScripts)
$SkyUIDir = Find-DirWith -Dirs $SkyUICandidates -Files @("SKI_ConfigBase.psc")
if (-not $SkyUIDir) {
    $Problems += "SkyUI SDK (SKI_ConfigBase.psc) not found. Pass -SkyUISdk <folder> or set SKYUI_SDK. Get it from https://github.com/schlangster/skyui/wiki (SkyUI SDK)."
}

foreach ($x in $ExtraImports) {
    if (-not (Test-Path $x)) { $Problems += "Extra import folder not found: $x" }
}

if ($Problems.Count -gt 0) { throw ("Cannot compile:`n  " + ($Problems -join "`n  ")) }

$Imports = @($PapyrusDir, $SkseDir, $SkyUIDir, $VanillaDir) + $ExtraImports
$Imports = $Imports | Where-Object { $_ } | Select-Object -Unique
$ImportArg = "-i=" + ($Imports -join ";")

# --- Pick scripts -----------------------------------------------------------
$AllPsc = @(Get-ChildItem -Path $PapyrusDir -Filter *.psc -File)
if ($AllPsc.Count -eq 0) { throw "No .psc files found in $PapyrusDir" }
if ($Scripts.Count -gt 0) {
    $want = $Scripts | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension($_) }
    $Selected = @($AllPsc | Where-Object { $want -contains $_.BaseName })
    $unknown  = @($want | Where-Object { $n = $_; -not ($AllPsc | Where-Object { $_.BaseName -eq $n }) })
    if ($unknown.Count -gt 0) { throw "Unknown script(s): $($unknown -join ', ')" }
} else {
    $Selected = @($AllPsc)
}

New-Item -ItemType Directory -Force -Path $CompiledDir | Out-Null

Write-Host "PrintScreen V5 $Version"
Write-Host "Compiler : $Compiler"
Write-Host "Imports  :"
$Imports | ForEach-Object { Write-Host "  $_" }
Write-Host "Output   : $CompiledDir"
Write-Host ""

$log = New-Object System.Collections.Generic.List[string]
$log.Add("PRINTSCREENV5 $Version PAPYRUS COMPILATION")
$log.Add("Date     : $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
$log.Add("Compiler : $Compiler")
$log.Add("Imports  : $($Imports -join ';')")
$log.Add("Output   : $CompiledDir")
$log.Add("")

# --- Compile ----------------------------------------------------------------
$Failed = @()
Push-Location $PapyrusDir
try {
    foreach ($psc in $Selected) {
        $cArgs = @($psc.Name, "-f=$FlagsName", $ImportArg, "-o=$CompiledDir")
        if ($Optimize) { $cArgs += "-optimize" }

        $before = Get-Date
        $out = & $Compiler @cArgs 2>&1 | ForEach-Object { "$_" }
        $code = $LASTEXITCODE

        $log.Add("==== $($psc.Name) (exit $code)")
        $out | ForEach-Object { $log.Add($_) }
        $log.Add("")

        # The compiler names the .pex after the Scriptname line, which may differ
        # in case from the file name; Windows paths are case-insensitive.
        $pex = Join-Path $CompiledDir ($psc.BaseName + ".pex")
        $fresh = (Test-Path $pex) -and ((Get-Item $pex).LastWriteTime -ge $before.AddSeconds(-2))

        if ($code -eq 0 -and $fresh) {
            Write-Host ("  OK    {0}" -f $psc.Name) -ForegroundColor Green
        } else {
            $Failed += $psc.Name
            Write-Host ("  FAIL  {0}" -f $psc.Name) -ForegroundColor Red
            $out | Where-Object { $_ -match '\(\d+,\d+\):' } | Select-Object -First 10 | ForEach-Object { Write-Host "        $_" -ForegroundColor Red }
        }
    }
} finally {
    Pop-Location
    Set-Content -LiteralPath $LogFile -Value $log -Encoding UTF8
}

Write-Host ""
Write-Host "Log: $LogFile"
if ($Failed.Count -gt 0) {
    Write-Host "$($Failed.Count) of $($Selected.Count) script(s) failed: $($Failed -join ', ')" -ForegroundColor Red
    exit 1
}
Write-Host "All $($Selected.Count) script(s) compiled." -ForegroundColor Green
