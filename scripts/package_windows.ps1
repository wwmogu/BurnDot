<#
.SYNOPSIS
  Build BurnDot with MSVC (Release, x64) and write a release zip plus SHA256SUMS.

.DESCRIPTION
  Run from a Developer PowerShell for VS 2022 (cmake and cl on PATH). The zip holds
  the two executables, the READMEs, the changelog, LICENSE and THIRD_PARTY_NOTICES.md.
  Output goes to dist\ in the repository root. Nothing is pushed or uploaded.

.PARAMETER BuildDir
  Reuse this already-built directory (it must contain burndot.exe, directly or under Release\).
  omitted, a temporary build directory is created and removed afterwards.
#>
param([string]$BuildDir = "")

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$cmake = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
if ($cmake -notmatch 'project\(burndot VERSION ([0-9]+\.[0-9]+\.[0-9]+)') { throw "Could not read the version from CMakeLists.txt" }
$version = $Matches[1]
$header = Get-Content (Join-Path $root "include\burndot\burndot.hpp") -Raw
if ($header -notmatch 'kVersion = "([0-9]+\.[0-9]+\.[0-9]+)"') { throw "Could not read kVersion" }
if ($Matches[1] -ne $version) { throw "Version mismatch: CMakeLists.txt $version, kVersion $($Matches[1])" }

$temp = $false
if (-not $BuildDir) {
    $BuildDir = Join-Path ([IO.Path]::GetTempPath()) ("burndot-pkg-" + [guid]::NewGuid().ToString("N"))
    $temp = $true
    cmake -S $root -B $BuildDir -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
    cmake --build $BuildDir --config Release
    if ($LASTEXITCODE -ne 0) { throw "cmake build failed" }
}
$release = Join-Path $BuildDir "Release"
if (-not (Test-Path (Join-Path $release "burndot.exe"))) { $release = $BuildDir }  # single-config generators such as Ninja
foreach ($exe in "burndot.exe", "burndot-cli.exe") {
    if (-not (Test-Path (Join-Path $release $exe))) { throw "Missing $exe in $release" }
}

$name = "BurnDot-$version-windows-x64"
$stage = Join-Path ([IO.Path]::GetTempPath()) ("burndot-stage-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $stage | Out-Null
Copy-Item (Join-Path $release "burndot.exe") $stage
Copy-Item (Join-Path $release "burndot-cli.exe") $stage
foreach ($f in "README.md", "README_CN.md", "CHANGELOG.md", "LICENSE", "THIRD_PARTY_NOTICES.md") {
    Copy-Item (Join-Path $root $f) $stage
}

$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force -Path $dist | Out-Null
$zip = Join-Path $dist "$name.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
Set-Content -Path (Join-Path $dist "SHA256SUMS.txt") -Value "$hash  $name.zip" -Encoding ascii
Remove-Item -Recurse -Force $stage
if ($temp) { Remove-Item -Recurse -Force $BuildDir }
Write-Host "wrote $zip"
Write-Host "sha256 $hash"
