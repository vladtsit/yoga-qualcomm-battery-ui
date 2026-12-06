[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $Repository,

    [Parameter(Mandatory)]
    [string] $Manifest,

    [Parameter(Mandatory)]
    [string] $Icon
)

$ErrorActionPreference = 'Stop'
$repositoryPath = (Resolve-Path -LiteralPath $Repository).Path
$manifestText = Get-Content -LiteralPath $Manifest -Raw
$mainText = Get-Content -LiteralPath (Join-Path $repositoryPath 'src\main.cpp') -Raw
$cmakeText = Get-Content -LiteralPath (Join-Path $repositoryPath 'CMakeLists.txt') -Raw
$servicesText = Get-Content -LiteralPath (
    Join-Path $repositoryPath 'src\windows_services.cpp') -Raw
$servicesHeader = Get-Content -LiteralPath (
    Join-Path $repositoryPath 'include\windows_services.h') -Raw
$packageText = Get-Content -LiteralPath (
    Join-Path $repositoryPath 'scripts\Package-Release.ps1') -Raw

if ($manifestText -notmatch 'requestedExecutionLevel level="requireAdministrator"') {
    throw 'The application manifest must require administrator elevation at startup.'
}
$hasControlIdentity = $manifestText -match 'name="vladtsit.YogaBatteryControl"'
$hasLegacyMainName = $mainText -match 'YogaBatteryTray'
if (-not $hasControlIdentity -or $hasLegacyMainName) {
    throw 'The standalone product identity must be Yoga Battery Control.'
}
$hasControlOutputName = $cmakeText -match 'OUTPUT_NAME "YogaBatteryControl"'
$hasControlPackageName = $packageText -match 'YogaBatteryControl-\$Version-win-arm64'
if (-not $hasControlOutputName -or -not $hasControlPackageName) {
    throw 'The executable and package naming must use Yoga Battery Control.'
}
if ($manifestText -match 'requestedExecutionLevel level="asInvoker"') {
    throw 'The application manifest must not retain asInvoker.'
}
if ($mainText -match 'ShellExecuteExW|--apply|NIM_ADD|Shell_NotifyIconW') {
    throw 'The standalone application retained a tray or elevated-child writer path.'
}
$mainWritesDiagnostics =
    $mainText -match 'WindowsDiagnosticLog|Open log|\.log|diagnostic_log_|ShellExecuteW'
$servicesWriteDiagnostics =
    $servicesText -match 'WindowsDiagnosticLog|YogaBatteryControl\.log'
$headerWritesDiagnostics =
    $servicesHeader -match 'WindowsDiagnosticLog'
$writesDiagnostics = $mainWritesDiagnostics `
    -or $servicesWriteDiagnostics `
    -or $headerWritesDiagnostics
if ($writesDiagnostics) {
    throw 'The application must not contain logging or a log-viewer path.'
}
if ($mainText -match 'WS_OVERLAPPEDWINDOW|WS_THICKFRAME|WS_MAXIMIZEBOX') {
    throw 'The standalone application window must remain non-resizable and non-maximizable.'
}
if ($mainText -notmatch 'WM_GETMINMAXINFO') {
    throw 'The fixed window must clamp minimum and maximum track sizes.'
}
if ($cmakeText -notmatch 'target_link_libraries\(yoga_core_tests PRIVATE yoga_core\)') {
    throw 'The test binary must link only the non-writing core library.'
}

'Startup elevation and no-writer-child invariants passed.'

$iconBytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Icon).Path)
$tooShort = $iconBytes.Length -lt 6
$wrongImageCount = $iconBytes.Length -ge 6 `
    -and [BitConverter]::ToUInt16($iconBytes, 4) -ne 8
if ($tooShort -or $wrongImageCount) {
    throw 'The generated ICO must contain the eight requested resolutions.'
}

$iconSizes = for ($index = 0; $index -lt 8; $index++) {
    $entry = 6 + (16 * $index)
    $width = if ($iconBytes[$entry] -eq 0) { 256 } else { $iconBytes[$entry] }
    $height = if ($iconBytes[$entry + 1] -eq 0) { 256 } else { $iconBytes[$entry + 1] }
    "$width`x$height"
}
$expectedSizes = @(
    '16x16', '20x20', '24x24', '32x32',
    '48x48', '64x64', '128x128', '256x256')
if (($iconSizes -join ',') -ne ($expectedSizes -join ',')) {
    throw "Unexpected ICO resolutions: $($iconSizes -join ',')."
}

'Multi-resolution icon invariants passed.'
