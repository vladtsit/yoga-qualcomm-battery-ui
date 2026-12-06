# Yoga Battery Control

A small native Windows ARM64 standalone utility for reading battery telemetry
and requesting a charge limit on one strictly matched Lenovo Yoga Slim 7x
configuration. It is a Win32 C++20 application using only the Windows SDK.
There is no tray icon, hidden writer child, WebView, WinUI, .NET runtime,
installer, driver, or background service.

This project is independent and is not affiliated with Lenovo, Qualcomm, or
Microsoft. The behavioral basis is the separate
[yoga-qualcomm-battery](https://github.com/vladtsit/yoga-qualcomm-battery)
PowerShell utility. That source repository is not modified or required at
runtime.

## License and no warranty

This project is licensed under the [MIT License](LICENSE). It is provided
**"AS IS", WITHOUT WARRANTY OF ANY KIND**, express or implied, including the
warranties of merchantability, fitness for a particular purpose, and
noninfringement. In no event shall the authors or copyright holders be liable
for any claim, damages, or other liability arising from, out of, or in
connection with the software or its use, including asserted hardware, firmware,
battery, or battery-charging effects. The [LICENSE](LICENSE) contains the
controlling terms.

## v0.2.5 compact state layout

Version 0.2.5 removes the duplicated remembered-request line. The large value
shows the saved limit, while one state line below it shows either
`Pending: N% — press Set limit`, `Setting N%…`,
`Last successful request • no firmware readback`, or
`No limit request recorded`. Compatibility is folded into the concise metrics
line only when unsupported; there is no reserved hidden row. Card geometry and
control coordinates now share the same constants used by painting and DPI
surface classification.

## v0.2.4 final UI polish

Version 0.2.4 uses a crisp multi-resolution Windows ICO with 16 through 256
pixel images and removes avoidable workflow noise. A successful Set limit
updates inline (`Setting N%…` to the remembered limit) without a success modal.
The 40/60 physical-validation note remains in About and the manual matrix; it
is not repeated as a confirmation dialog. Refresh, Open log, and About are
available from the compact **More** menu.

Routine telemetry updates now invalidate only controls whose text changed and
do not erase/repaint the whole window or every child. Card/window theme
backgrounds remain opaque to preserve the v0.2.2 ghost-text fix.

## v0.2.2 static repaint fix

Version 0.2.2 fixes overlapping or ghosted static text while moving the charge
slider. Static controls now paint with opaque backgrounds matching their
window or card region, and changed text is erased and repainted immediately.
The state logic itself was correct; this release fixes transparent Win32 static
painting so `Pending`, `Setting`, and the remembered request appear as one clean
line.

## v0.2.3 fixed window size

Version 0.2.3 uses a fixed non-resizable 480×414 logical client area, with a
normal caption, system close, and minimize button but no maximize control or
size border. `WM_GETMINMAXINFO` fixes the DPI-adjusted outer dimensions so
border dragging and maximize/restore shortcuts cannot resize it. The same DPI
helper is used at startup and after `WM_DPICHANGED`, preserving the designed
content area at 100%, 125%, 150%, and 200%.

## v0.2.1 name and UI polish

Version 0.2.1 renames the product, executable, package, log, and settings
namespace to **Yoga Battery Control**. Existing remembered settings from
`HKCU\Software\YogaBatteryTray` are read once, written under
`HKCU\Software\YogaBatteryControl`, and the legacy key is then removed. The old
log folder is not deleted; new logs use
`%LOCALAPPDATA%\YogaBatteryControl\YogaBatteryControl.log`.

The main surface is simplified to a battery status card and a charge-limit card.
After dragging the four-stop slider, the state says
`Pending: 60% — press Set limit`. During the synchronous write it says
`Setting 60%…`; after successful request and settings save it says
`Last successful request: 60%`. A failed write restores the remembered thumb
position and says `Last successful request unchanged`.

## v0.2.0 standalone security and UX model

Version 0.2.0 replaces the tray utility with one elevated top-level application.
Windows requests UAC once when the executable starts. The application then
performs the narrow device-write operation in that same process, so subsequent
limit changes do not raise another UAC prompt.

The application rejects startup if its token is not elevated and also checks
elevation before every write. There is no unelevated fallback, hidden child
writer, `--apply` mode, or `runas` relaunch. The previous per-user Start with
Windows entry is removed during startup for compatibility cleanup.

This model deliberately keeps the whole process elevated. It removes repeated
UAC but is less least-privilege than the former tray model. It therefore keeps a
small four-preset write surface and re-runs all strict compatibility checks
immediately before every write.

## Charge-limit controls

The native slider has exactly four fixed stops: **40%, 60%, 80%, and 100%**.
All use a fixed 5-point restart hysteresis. Arrow, Page, Home, and End keyboard
navigation moves among only those four positions. Dragging or keyboard movement
changes a pending selection but does not write anything. **Set limit** performs
one direct elevated `DeviceIoControl` request.

At startup, the slider uses the remembered last successful request when one
exists. If there is no remembered value, it starts at 80% and says there is no
prior successful request. The prominent value is always labeled
**Last successful request; firmware readback unavailable**. It is not a live
firmware setting. The remembered value and slider position change only after a
successful driver request; failure or cancellation restores the prior remembered
position.

80/5 and 100/5 are the source utility's baseline. The requested 40/5 and 60/5
combinations require physical firmware behavior validation and show a warning
before sending. The UI, request builder, settings loader, and elevated device
writer reject all other ceilings and hysteresis values.

## Compatibility and safety boundary

Charge control is enabled only when all of these checks pass:

- system manufacturer is `LENOVO`;
- model starts with the supported machine type `83ED`;
- BIOS is exactly `NHCN62WW`;
- the `qcpmicglink` service image path is exactly
  `\SystemRoot\System32\DriverStore\FileRepository\qcpmicglink8380.inf_arm64_201a62abd5050d1f\qcpmicglink8380.sys`;
- the driver SHA-256 is exactly
  `7C7FAE2426BD1C55DC62223BE321456BF8B5AFF7DB175B9645A0E69CCD8F748B`.

The checks happen before a preset is writable and again in the same process
immediately before every request. Status telemetry remains available when
compatibility fails. There is no UI override or filename/remote-content input.

The request contains a fixed-size 12-byte structure:

- enable flag `1`;
- supported target ceiling 40, 60, 80, or 100;
- fixed restart delta `5`.

It is sent to `\\.\Global\QCOMBATTMGR` with IOCTL `0x80092044`. A successful
return does not provide firmware readback. Setting a lower ceiling does not
actively drain a battery that is already above it.

## Why elevation is requested at startup

`QCOMBATTMGR` is admin-access-controlled. The v0.2.0 security model requests
elevation once for the standalone process because the user requested removal of
repeated UAC prompts. The application therefore intentionally has a larger
privileged lifetime than a thin tray plus one-shot writer, but its write API is
limited to the four allowlisted commands and has no plug-in, file input, remote
content, shell, or general command execution.

A future installer could reduce that privilege by installing a signed executable
under admin-protected Program Files and optionally providing a strict privileged
broker or scheduled task. That broker should accept only the four preset
commands and require secure ACLs, tamper-resistant installation, and code
signing. None of that is silently added to this portable build, and no blanket
"always trusted" setting exists for an arbitrary unsigned portable executable.

## Telemetry and diagnostics

The window displays:

- battery percentage and charging state;
- AC adapter state;
- battery power and remaining energy;
- estimated runtime when Windows reports it.

`GetSystemPowerStatus` and `CallNtPowerInformation(SystemBatteryState)` provide
the readings. Unknown values are displayed as unavailable, not zero. Positive
numbers have no leading `+`; negative discharging power retains `-`; an actual
reported zero remains `0.0`.

Privacy-safe diagnostics are stored at
`%LOCALAPPDATA%\YogaBatteryControl\YogaBatteryControl.log`. The path is
resolved with
the Windows known-folder API so an elevated process uses the interactive user's
per-user location. **Open log** and the normal window display that path.

The log records timestamps, process/elevation state, selected preset, compatibility
stages/reasons, Win32/device errors, and exit stages. It does not record serials,
credentials, full registry dumps, device inventory, or sensitive environment
data. It rotates at 512 KiB to one `YogaBatteryControl.log.old`. Log failures are
reported explicitly and never cause a failed operation to be presented as a
success.

A successful request should include `ui.set_limit`, `write.compatibility.passed`,
`driver.request.validated`, `driver.open.success`, `driver.write.success`, and
`last_request.saved`.

## Portable release

Download the ARM64 ZIP, verify `SHA256SUMS`, extract it, and run
`YogaBatteryControl.exe`. The manifest requests administrator elevation at startup.
No installer is required.

Release binaries are unsigned. SmartScreen or organizational policy may warn or
block the executable. Verify the release checksum and follow local policy; do
not disable security controls. The normal portable app does not add Start with
Windows behavior.

Per-user settings in `HKCU\Software\YogaBatteryControl` contain only the last
successfully requested ceiling and hysteresis. No serial numbers, device content,
credentials, or general device inventory is saved. Legacy
`Software\YogaBatteryTray` values are migrated once.

## Development

Requirements:

- Windows 11;
- Visual Studio 2022 C++ Desktop workload with ARM64 tools;
- Windows SDK;
- CMake 3.24 or newer.

```powershell
cmake -S . -B build-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-x64 --config Release
ctest --test-dir build-x64 -C Release --output-on-failure

cmake -S . -B build-arm64 -G "Visual Studio 17 2022" -A ARM64 -DYOGA_BUILD_TESTS=OFF
cmake --build build-arm64 --config Release
```

CTest covers the four-preset allowlist, fixed delta, request/ABI sizes, telemetry
unknowns, strict compatibility decisions, log rotation, numeric display, and
startup-elevation invariants. The test executable links only the non-writing
core library and does not receive the app's administrator manifest.

Version tags run warning-clean x64 tests, build ARM64, and attach the portable
ZIP plus SHA-256 checksum to a GitHub prerelease.

## Physical validation still required

Automated builds cannot establish Qualcomm firmware behavior. Test on a physical
Lenovo 83ED with BIOS `NHCN62WW` and the exact driver path/hash above.

| Check | Expected result |
| --- | --- |
| Launch the ARM64 standalone app | One UAC prompt at startup; the standard window opens elevated. |
| Slider keyboard/pointer use | Exactly 40/60/80/100 stops; moving the thumb does not write; Set limit writes. |
| 80/5 below 80% | One direct elevated write; observe charging stop near 80%; no readback claim. |
| 100/5 at 80% on AC | One direct elevated write; observe charging resume above 80%. |
| 40/5 and 60/5 | Physical-warning confirmation; observe firmware stopping behavior independently. |
| Set failure, cancellation, or compatibility change | Slider returns to the prior remembered position; remembered value is unchanged. |
| Successful write | Remembered percentage updates only after the driver request succeeds. |
| Wrong model, BIOS, path, or hash | Set limit remains disabled; telemetry remains available; no device open/write. |
| Telemetry/AC events | Percentage, state, power, energy, and runtime refresh; unknown values are not zero. |
| 100/125/150/200% DPI in light/dark mode | Window and slider labels remain readable without clipping. |
| Repeated 5-second refresh | No visible blink, background flash, or reappearing old text; only changed metrics repaint. |
| Slider move and Set limit success | Pending line changes once, Setting appears during the direct request, and Last successful appears without a modal. |
| 40/5 and 60/5 interaction | No extra confirmation dialog; physical behavior still must be observed before relying on these presets. |
| Loss or rejection of elevation | Startup is blocked; no unelevated fallback or device request occurs. |
| Open log and rotation | Per-user log opens; current and one `.old` file remain bounded at 512 KiB. |
| UAC policy and device behavior | UAC occurs only at startup; unsupported values and raw device calls remain unavailable. |

If an exact supported machine behaves unexpectedly, stop further charge requests.
