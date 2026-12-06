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
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$output = [IO.Path]::GetFullPath($OutputDirectory)
$staging = Join-Path $output 'staging'
$packageName = "YogaBatteryControl-$Version-win-arm64"
$zip = Join-Path $output "$packageName.zip"
$checksum = Join-Path $output 'SHA256SUMS'

if (Test-Path -LiteralPath $staging) {
    Remove-Item -LiteralPath $staging -Recurse -Force
}
[IO.Directory]::CreateDirectory($staging) | Out-Null
[IO.Directory]::CreateDirectory($output) | Out-Null

$candidate = Join-Path $build 'Release\YogaBatteryControl.exe'
if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
    throw "ARM64 executable not found at $candidate"
}
Copy-Item -LiteralPath $candidate -Destination $staging
Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination $staging
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination $staging
Copy-Item -LiteralPath (Join-Path $root 'SECURITY.md') -Destination $staging

if (Test-Path -LiteralPath $zip) {
    Remove-Item -LiteralPath $zip -Force
}
Compress-Archive -Path (Join-Path $staging '*') -DestinationPath $zip
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $([IO.Path]::GetFileName($zip))" | Set-Content -LiteralPath $checksum -Encoding ascii
Remove-Item -LiteralPath $staging -Recurse -Force

Write-Output $zip
Write-Output $checksum
