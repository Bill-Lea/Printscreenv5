# Shared helpers for the PrintScreen V5 build / packaging scripts.
# Dot-source this file:   . (Join-Path $PSScriptRoot "Common.ps1")

function Find-SevenZip {
    $cmd = Get-Command 7z.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($p in @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe")) {
        if (Test-Path $p) { return $p }
    }
    throw "7z.exe not found. Install 7-Zip or add it to PATH."
}

# The single source of the version is project(... VERSION x.y.z) in the
# top-level CMakeLists.txt (it feeds VersionInfo.h and version.rc). vcpkg.json
# carries a copy in "version-string"; the two must agree or the scripts stop.
function Get-ProjectVersion {
    param([Parameter(Mandatory)][string]$RepoRoot)

    $cmakeText = Get-Content -LiteralPath (Join-Path $RepoRoot "CMakeLists.txt") -Raw
    $m = [regex]::Match($cmakeText, '(?is)project\s*\(\s*\S+[^)]*?\bVERSION\s+(?<v>\d+\.\d+(\.\d+)?)')
    if (-not $m.Success) { throw "Could not find project(... VERSION x.y.z) in CMakeLists.txt" }
    $cmakeVersion = $m.Groups['v'].Value

    $manifest = Get-Content -LiteralPath (Join-Path $RepoRoot "vcpkg.json") -Raw | ConvertFrom-Json
    $vcpkgVersion = [string]$manifest.'version-string'
    if (-not $vcpkgVersion) { throw "vcpkg.json has no version-string" }

    if ($vcpkgVersion -ne $cmakeVersion) {
        throw "Version mismatch: CMakeLists.txt project(VERSION) is $cmakeVersion but vcpkg.json version-string is $vcpkgVersion. Make them the same."
    }
    return $cmakeVersion
}

# Commit, dirty state and release-tag state for a ref. Warns (does not stop)
# when the tree is dirty or tag v<Version> is missing / points elsewhere, so a
# test package can still be made before the release is tagged.
function Get-GitReleaseInfo {
    param(
        [Parameter(Mandatory)][string]$RepoRoot,
        [Parameter(Mandatory)][string]$Ref,
        [Parameter(Mandatory)][string]$Version
    )
    $commit = (& git -C $RepoRoot rev-parse "$Ref^{commit}" 2>$null)
    if ($LASTEXITCODE -ne 0 -or -not $commit) { throw "git could not resolve ref '$Ref'" }
    $commit = $commit.Trim()

    $dirty = [bool](& git -C $RepoRoot status --porcelain --untracked-files=no)

    $tag = "v$Version"
    $tagCommit = (& git -C $RepoRoot rev-parse --verify --quiet "$tag^{commit}" 2>$null)
    $global:LASTEXITCODE = 0
    if ($tagCommit) { $tagCommit = $tagCommit.Trim() }

    $tagState = if (-not $tagCommit) { "missing" }
                elseif ($tagCommit -eq $commit) { "ok" }
                else { "elsewhere" }

    return [pscustomobject]@{
        Commit    = $commit
        Dirty     = $dirty
        Tag       = $tag
        TagCommit = $tagCommit
        TagState  = $tagState
    }
}

function Write-GitReleaseWarnings {
    param([Parameter(Mandatory)]$Info, [Parameter(Mandatory)][string]$Ref)
    if ($Info.Dirty) {
        Write-Warning "Working tree has uncommitted changes. Output records commit $($Info.Commit), which may not match what you built."
    }
    switch ($Info.TagState) {
        "missing"   { Write-Warning "Tag $($Info.Tag) does not exist yet. Create it on $($Info.Commit) before publishing:  git tag $($Info.Tag) $($Info.Commit)" }
        "elsewhere" { Write-Warning "Tag $($Info.Tag) points at $($Info.TagCommit), not at $Ref ($($Info.Commit))." }
    }
}

# Installed vcpkg ports for the build, read from build\vcpkg_installed\vcpkg\info.
# Returns @{ port = version }. vcpkg-* ports (vcpkg-cmake, vcpkg-cmake-config,
# vcpkg-get-python-packages, ...) are CMake helper scripts used only while
# building other ports; they contribute no code to the DLL and are skipped.
function Get-InstalledVcpkgPorts {
    param([Parameter(Mandatory)][string]$BuildDir)
    $infoDir = Join-Path $BuildDir "vcpkg_installed\vcpkg\info"
    if (-not (Test-Path $infoDir)) { throw "Missing $infoDir -- run 'cmake --preset release' first." }
    $ports = @{}
    Get-ChildItem -Path $infoDir -Filter *.list | ForEach-Object {
        if ($_.BaseName -match '^(?<port>[a-z0-9\-]+)_(?<ver>[^_]+)_') {
            if ($Matches.port -notlike "vcpkg-*") { $ports[$Matches.port] = $Matches.ver }
        }
    }
    return $ports
}

# Names that LICENSES.md must mention for each vcpkg port (any one is enough).
$script:LicenseNames = @{
    "directxmath"   = @("DirectXMath")
    "directxtex"    = @("DirectXTex")
    "directxtk"     = @("DirectXTK")
    "fmt"           = @("fmt")
    "libpng"        = @("libpng")
    "zlib"          = @("zlib")
    "lodepng"       = @("lodepng")
    "nlohmann-json" = @("nlohmann-json", "nlohmann")
    "opencv4"       = @("OpenCV")
    "rapidcsv"      = @("rapidcsv")
    "simpleini"     = @("simpleini")
    "spdlog"        = @("spdlog")
    "toml11"        = @("toml11")
    "xbyak"         = @("xbyak")
}

# Returns the ports whose license notice is not found in LICENSES.md.
function Get-LicenseGaps {
    param(
        [Parameter(Mandatory)][string]$RepoRoot,
        [Parameter(Mandatory)][string[]]$Ports
    )
    $path = Join-Path $RepoRoot "LICENSES.md"
    if (-not (Test-Path $path)) { return $Ports }
    $text = Get-Content -LiteralPath $path -Raw
    $gaps = @()
    foreach ($port in $Ports) {
        $names = $script:LicenseNames[$port]
        if (-not $names) { $names = @($port) }
        $found = $false
        foreach ($n in $names) {
            if ($text -match ('(?i)\b' + [regex]::Escape($n) + '\b')) { $found = $true; break }
        }
        if (-not $found) { $gaps += $port }
    }
    return $gaps
}

# Recursive copy that skips named directories (e.g. .git) and file patterns.
# Uses robocopy so long paths and read-only attributes in fetched git trees
# don't trip Copy-Item.
function Copy-Tree {
    param(
        [Parameter(Mandatory)][string]$Source,
        [Parameter(Mandatory)][string]$Destination,
        [string[]]$ExcludeDirs = @(),
        [string[]]$ExcludeFiles = @()
    )
    New-Item -ItemType Directory -Force -Path $Destination | Out-Null
    $rcArgs = @($Source, $Destination, "/E", "/NFL", "/NDL", "/NJH", "/NJS", "/NC", "/NS", "/NP", "/R:1", "/W:1")
    if ($ExcludeDirs.Count  -gt 0) { $rcArgs += "/XD"; $rcArgs += $ExcludeDirs }
    if ($ExcludeFiles.Count -gt 0) { $rcArgs += "/XF"; $rcArgs += $ExcludeFiles }
    & robocopy @rcArgs | Out-Null
    # robocopy exit codes 0-7 are success; 8+ are failures.
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE) copying $Source -> $Destination" }
    $global:LASTEXITCODE = 0
}
