param(
    [string]$Tag = "",
    [string]$Configuration = "Release",
    [string]$OutputDir = "",
    [ValidateSet("stable", "prerelease")][string]$Channel = "stable"
)

$ErrorActionPreference = "Stop"

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")

$infoPath = Join-Path $repoRoot "src\Core\info.h"
$infoText = Get-Content -Raw $infoPath

if ([string]::IsNullOrWhiteSpace($Tag)) {
    # MOD_VERSION is built from numbers (see info.h): v<base major>.<minor>.<patch>.<build>+<dash major>.<dash minor>
    $parts = @{}
    foreach ($name in @("MOD_BASE_VERSION_MAJOR", "MOD_BASE_VERSION_MINOR", "MOD_BASE_VERSION_PATCH", "MOD_BASE_VERSION_BUILD", "MOD_DASH_VERSION_MAJOR", "MOD_DASH_VERSION_MINOR")) {
        if ($infoText -notmatch ('#define\s+' + $name + '\s+(\d+)')) {
            throw "Could not read $name from $infoPath"
        }
        $parts[$name] = $Matches[1]
    }
    $Tag = "v{0}.{1}.{2}.{3}+{4}.{5}" -f $parts["MOD_BASE_VERSION_MAJOR"], $parts["MOD_BASE_VERSION_MINOR"], $parts["MOD_BASE_VERSION_PATCH"], $parts["MOD_BASE_VERSION_BUILD"], $parts["MOD_DASH_VERSION_MAJOR"], $parts["MOD_DASH_VERSION_MINOR"]
}

if ($infoText -notmatch '#define\s+MOD_MINIMUM_FROM_VERSION\s+"([^"]+)"') {
    throw "Could not infer MOD_MINIMUM_FROM_VERSION from $infoPath"
}
$minimumFromVersion = $Matches[1]

# The game build this release is written against. An installed mod that finds itself on that
# build reads this list to know the release can be installed over it (UnsupportedBuildFlow.h).
$gameBuildPath = Join-Path $repoRoot "src\Core\SupportedGameBuild.h"
$gameBuildText = Get-Content -Raw $gameBuildPath
if ($gameBuildText -notmatch '#define\s+BBCF_SUPPORTED_GAME_BUILD_ID\s+"([0-9A-Fa-f]{8}-[0-9A-Fa-f]{8}-[0-9A-Fa-f]{8})"') {
    throw "Could not read BBCF_SUPPORTED_GAME_BUILD_ID from $gameBuildPath"
}
$supportedGameBuild = $Matches[1]
if ($gameBuildText -notmatch '#define\s+BBCF_SUPPORTED_GAME_STEAM_BUILD\s+"(\d+)"') {
    throw "Could not read BBCF_SUPPORTED_GAME_STEAM_BUILD from $gameBuildPath"
}
$gameSteamBuild = $Matches[1]

if ($Tag -notmatch '^v?\d+\.\d+(\.\d+)?(\.\d+)?(\+\d+\.\d+)?$') {
    throw "Tag must be semantic version text, e.g. v5.0 or v8.9.3+1.0"
}

$tagWithV = if ($Tag.StartsWith("v")) { $Tag } else { "v$Tag" }
$version = $tagWithV.Substring(1)
$outRoot = if ([string]::IsNullOrWhiteSpace($OutputDir)) {
    Join-Path $repoRoot "bin\$Configuration"
} else {
    if ([System.IO.Path]::IsPathRooted($OutputDir)) { $OutputDir } else { Join-Path $repoRoot $OutputDir }
}
$stage = Join-Path $repoRoot "build\release_package_stage\$tagWithV"
$zipName = "BBCF.IM.win-x86.$tagWithV.zip"
$zipPath = Join-Path $outRoot $zipName
$manifestPath = Join-Path $outRoot "update-manifest.json"

Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage | Out-Null
New-Item -ItemType Directory -Force $outRoot | Out-Null

Copy-Item (Join-Path $repoRoot "bin\$Configuration\dinput8.dll") (Join-Path $stage "dinput8.dll") -Force
Copy-Item (Join-Path $repoRoot "bin\$Configuration\BBCFIMUpdater.exe") (Join-Path $stage "BBCFIMUpdater.exe") -Force
Copy-Item (Join-Path $repoRoot "USER_README.txt") (Join-Path $stage "USER_README.txt") -Force

Remove-Item -Force $zipPath -ErrorAction SilentlyContinue
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zipPath -Force
$sha = (Get-FileHash -Algorithm SHA256 $zipPath).Hash.ToLowerInvariant()
$size = (Get-Item $zipPath).Length

$manifest = [ordered]@{
    schemaVersion = 1
    version = $version
    tag = $tagWithV
    channel = $Channel
    os = "win"
    arch = "x86"
    assetName = $zipName
    sha256 = $sha
    entryDll = "dinput8.dll"
    minimumSupportedVersion = $minimumFromVersion
    supportedGameBuilds = @($supportedGameBuild)
    gameSteamBuild = $gameSteamBuild
}

$manifestJson = $manifest | ConvertTo-Json -Depth 4
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($manifestPath, $manifestJson, $utf8NoBom)

# Archive the symbols for exactly this binary before bin\ is cleaned. A crash dump names
# the mod's frames as raw "dinput8+0x<rva>" offsets, and only the .pdb built alongside the
# shipped DLL turns those back into function names - regenerating it later produces a
# different binary and does not match. The DLL is kept next to it so the pair stays
# self-consistent even after the staging folder is rebuilt.
$symbolDir = Join-Path $repoRoot "build\symbols\$tagWithV\$Configuration"
New-Item -ItemType Directory -Force $symbolDir | Out-Null
foreach ($symFile in @("dinput8.pdb", "dinput8.dll")) {
    $symSource = Join-Path $outRoot $symFile
    if (Test-Path $symSource) {
        Copy-Item $symSource (Join-Path $symbolDir $symFile) -Force
    }
}
Write-Host "Archived symbols to $symbolDir"

Remove-Item -Force (Join-Path $outRoot "dinput8.pdb") -ErrorAction SilentlyContinue
Remove-Item -Force (Join-Path $outRoot "BBCFIMUpdater.exe") -ErrorAction SilentlyContinue
Remove-Item -Force (Join-Path $outRoot "BBCFIMUpdater.pdb") -ErrorAction SilentlyContinue
Remove-Item -Force (Join-Path $outRoot "dinput8.dll") -ErrorAction SilentlyContinue
Remove-Item -Force (Join-Path $outRoot "settings.ini") -ErrorAction SilentlyContinue
Remove-Item -Force (Join-Path $outRoot "palettes.ini") -ErrorAction SilentlyContinue

Write-Host "Wrote $zipPath"
Write-Host "Wrote $manifestPath"
Write-Host "SHA-256 $sha"
Write-Host "Size $size"
Write-Host "Upload everything in $outRoot to the GitHub release."
