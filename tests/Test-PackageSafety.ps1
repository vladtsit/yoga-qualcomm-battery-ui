[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $Repository
)

$ErrorActionPreference = 'Stop'
$repositoryPath = (Resolve-Path -LiteralPath $Repository).Path
$testRoot = Join-Path (
    [IO.Path]::GetTempPath()) (
    'YogaBatteryControl-package-test-' + [Guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($testRoot) | Out-Null

try {
    $missingBuild = Join-Path $testRoot 'missing-build'
    $output = Join-Path $testRoot 'output'
    $fixedStaging = Join-Path $output 'staging'
    [IO.Directory]::CreateDirectory($fixedStaging) | Out-Null
    [IO.File]::WriteAllText(
        (Join-Path $fixedStaging 'keep.txt'),
        'must survive')

    $failed = $false
    try {
        & (Join-Path $repositoryPath 'scripts\Package-Release.ps1') `
            -BuildDirectory $missingBuild `
            -OutputDirectory $output `
            -Version test
    } catch {
        $failed = $true
    }
    if (-not $failed) {
        throw 'Package script accepted a missing build directory.'
    }
    if (-not (Test-Path -LiteralPath (
            Join-Path $fixedStaging 'keep.txt') -PathType Leaf)) {
        throw 'Package validation removed an unrelated fixed staging directory.'
    }

    $scriptText = Get-Content -LiteralPath (
        Join-Path $repositoryPath 'scripts\Package-Release.ps1') -Raw
    if ($scriptText -match 'Join-Path\s+\$output\s+''staging''') {
        throw 'Package script still targets a fixed staging directory.'
    }
    if ($scriptText -notmatch 'Guid.*NewGuid') {
        throw 'Package script does not use a unique staging directory.'
    }
} finally {
    if (Test-Path -LiteralPath $testRoot -PathType Container) {
        Remove-Item -LiteralPath $testRoot -Recurse -Force
    }
}

'Package staging safety invariants passed.'
