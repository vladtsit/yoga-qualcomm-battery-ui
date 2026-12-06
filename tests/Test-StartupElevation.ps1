[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $Repository,

    [Parameter(Mandatory)]
    [string] $Manifest
)

$ErrorActionPreference = 'Stop'
$repositoryPath = (Resolve-Path -LiteralPath $Repository).Path
$manifestText = Get-Content -LiteralPath $Manifest -Raw
$mainText = Get-Content -LiteralPath (Join-Path $repositoryPath 'src\main.cpp') -Raw
$cmakeText = Get-Content -LiteralPath (Join-Path $repositoryPath 'CMakeLists.txt') -Raw

if ($manifestText -notmatch 'requestedExecutionLevel level="requireAdministrator"') {
    throw 'The application manifest must require administrator elevation at startup.'
}
if ($manifestText -match 'requestedExecutionLevel level="asInvoker"') {
    throw 'The application manifest must not retain asInvoker.'
}
if ($mainText -match 'ShellExecuteExW|--apply|NIM_ADD|Shell_NotifyIconW') {
    throw 'The standalone application retained a tray or elevated-child writer path.'
}
if ($cmakeText -notmatch 'target_link_libraries\(yoga_core_tests PRIVATE yoga_core\)') {
    throw 'The test binary must link only the non-writing core library.'
}

'Startup elevation and no-writer-child invariants passed.'
