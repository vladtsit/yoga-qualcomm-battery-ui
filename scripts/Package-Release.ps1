[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $BuildDirectory,

    [Parameter(Mandatory)]
    [string] $OutputDirectory,

    [string] $Version = '1.0.0'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$buildPath = Get-Item -LiteralPath $BuildDirectory -ErrorAction Stop
if (-not $buildPath.PSIsContainer) {
    throw "BuildDirectory must be a directory: $BuildDirectory"
}
$build = $buildPath.FullName
$output = [IO.Path]::GetFullPath($OutputDirectory)
if ($output -eq [IO.Path]::GetPathRoot($output)) {
    throw 'OutputDirectory cannot be a filesystem root.'
}
if ($output -eq $build) {
    throw 'OutputDirectory cannot be the build directory.'
}
$candidate = Join-Path $build 'Release\YogaBatteryControl.exe'
$requiredSources = @(
    (Join-Path $root 'README.md'),
    (Join-Path $root 'LICENSE'),
    (Join-Path $root 'SECURITY.md')
)
if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
    throw "ARM64 executable not found at $candidate"
}
foreach ($source in $requiredSources) {
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
        throw "Required package file not found at $source"
    }
}

[IO.Directory]::CreateDirectory($output) | Out-Null
$staging = Join-Path $output (
    'staging-' + [Guid]::NewGuid().ToString('N'))
$packageName = "YogaBatteryControl-$Version-win-arm64"
$zip = Join-Path $output "$packageName.zip"
$checksum = Join-Path $output 'SHA256SUMS'

[IO.Directory]::CreateDirectory($staging) | Out-Null

try {
    Copy-Item -LiteralPath $candidate -Destination $staging
    foreach ($source in $requiredSources) {
        Copy-Item -LiteralPath $source -Destination $staging
    }

    if (Test-Path -LiteralPath $zip) {
        Remove-Item -LiteralPath $zip -Force
    }
    Compress-Archive -Path (Join-Path $staging '*') -DestinationPath $zip
    $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $([IO.Path]::GetFileName($zip))" |
        Set-Content -LiteralPath $checksum -Encoding ascii
} finally {
    if (Test-Path -LiteralPath $staging -PathType Container) {
        Remove-Item -LiteralPath $staging -Recurse -Force
    }
}

Write-Output $zip
Write-Output $checksum
