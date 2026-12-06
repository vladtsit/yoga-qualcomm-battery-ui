# Yoga Battery Tray

A small native Windows ARM64 tray utility for reading battery telemetry and
requesting a charge ceiling on one strictly matched Lenovo Yoga Slim 7x
configuration. It is implemented in Win32 C++20 and uses the Windows SDK only.
There is no WebView, WinUI, .NET runtime, installer, driver, or background
service.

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

## v0.1.3 one-click presets

Version 0.1.3 fixes confusing preset semantics. **Set 80%** and **Set 100%**
are now one-click verified actions: each sets the ceiling and the 5-point
hysteresis, then immediately enters the same validated Apply/UAC path. **Apply**
remains available for custom values, including experimental combinations.
Preset clicks still cannot write without passing all compatibility, hash, and
elevation checks.

## v0.1.2 Apply diagnostics

Version 0.1.2 fixes cases where **Apply** could appear to do nothing because a
Shell/UAC cancellation, launch failure, missing process handle, or elevated
writer failure was not surfaced. Apply now uses its popup as the Shell owner,
allows normal Windows/UAC UI, reports every launch failure or cancellation, and
records the child exit result. A custom-value write starts from **Apply**; the
verified Set 80%/100% buttons also request one UAC prompt and write immediately.

## v0.1.1 compatibility fix

Version 0.1.1 fixes an issue where the exact supported `qcpmicglink` service
path could incorrectly disable presets and **Apply** when Windows stored
`ImagePath` as `REG_EXPAND_SZ`. Both `REG_SZ` and `REG_EXPAND_SZ` are now read
as the raw stored string and compared exactly; other registry kinds are still
rejected, and environment-variable expansion is not performed.

**Set 80%** and **Set 100%** are verified one-click writes that immediately
request one UAC prompt. **Apply** is the hardware-write action for custom values
and also requests one UAC prompt. Presets are not silent writes: UAC remains
required because the access-controlled Qualcomm device is writable only with
administrator rights, matching the source PowerShell utility's `Open`/`Set`
requirement.

## Compatibility and safety boundary

Charge control is enabled only when all of these checks pass:

- system manufacturer is `LENOVO`;
- model starts with the supported machine type `83ED`;
- BIOS is exactly `NHCN62WW`;
- the `qcpmicglink` service image path is exactly
  `\SystemRoot\System32\DriverStore\FileRepository\qcpmicglink8380.inf_arm64_201a62abd5050d1f\qcpmicglink8380.sys`;
- the driver SHA-256 is exactly
  `7C7FAE2426BD1C55DC62223BE321456BF8B5AFF7DB175B9645A0E69CCD8F748B`.

The checks happen before **Apply** is offered and again in the elevated writer.
There is no UI override. Telemetry remains available when compatibility fails.
Windows Update changing the BIOS or driver must disable charge control until the
new combination has been independently analyzed.

The tray process runs unelevated. A preset Set action or custom Apply relaunches
the same executable as
`--apply --limit N --hysteresis N` with `runas`, causing one UAC prompt for that
single request. The elevated process validates everything again, sends one
12-byte request to `\\.\Global\QCOMBATTMGR` using IOCTL `0x80092044`, and exits.
It does not open a permanent elevated service or keep the tray app elevated.

The request fields are an enable flag of `1`, the target ceiling, and the
restart delta. The known combinations are 80% or 100% with a 5-point
restart delta. Custom ceilings from 1 through 100 and hysteresis from 1 through
20 are accepted when hysteresis is smaller than the ceiling, but combinations
other than 80/5 and 100/5 are explicitly marked experimental.

There is no firmware readback. Saved and displayed values are always labeled
**last requested**. A successful return from `DeviceIoControl` does not prove
where firmware will stop charging; observe the battery behavior. Setting a lower
ceiling does not actively drain a battery that is already above it.

## Diagnostics

The tray writes privacy-safe diagnostics to
`%LOCALAPPDATA%\YogaBatteryTray\YogaBatteryTray.log`, which remains writable
even when the portable executable folder is read-only. The log is shown in
**About** and can be opened from the right-click tray menu. It records only
timestamps, process mode/elevation state, charge values, compatibility stages
and reasons, fixed launch/write errors, and exit codes. It does not record
serials, credentials, full registry dumps, app/device inventory, or full driver
contents.

The log rotates once at 512 KiB to `YogaBatteryTray.log.old`; older data is
replaced. If logging is unavailable, Apply and the Open log/About UI report
the expected path and Windows error instead of silently discarding the failure.

For a successful preset or custom Apply, the log should progress through:

1. `ui.direct_preset` for Set 80%/100% when used, then `apply.clicked`, field
   validation, and compatibility pass;
2. `shell.execute.invoked`, `shell.child.started`, and the one elevated child;
3. `elevated.confirmed`, `elevated.compatibility.passed`, and request
   validation;
4. `driver.open.success` and `driver.write.success`;
5. `shell.child.exited` with `exit_code=0` and `last_request.saved`.

An UAC cancellation is logged as `shell.uac.cancelled`, while launch and writer
failures include their fixed stage name and Win32 error.

## Status

The popup displays:

- battery percentage and charging state;
- AC adapter state;
- signed battery power in watts (positive charging, negative discharging);
- remaining battery energy in Wh;
- estimated runtime while discharging on battery.

`GetSystemPowerStatus` and
`CallNtPowerInformation(SystemBatteryState)` supply the readings. Sentinel and
failed readings are shown as **Unavailable**, not as zero. Signed zero is
displayed only when Windows actually reports zero net battery power. It is not
AC adapter or wall power.

## Portable release

Download the ARM64 ZIP from a GitHub release, verify `SHA256SUMS`, extract it,
and run `YogaBatteryTray.exe`. No installation is required. Start with Windows
is off by default. If enabled, it stores only the quoted executable path under
the current user's Run key.

Release binaries are unsigned. Windows SmartScreen and organizational policy
may therefore warn or block the portable executable. Review the source, verify
the release checksum, and follow the applicable local software policy; the
project does not ask you to disable security controls.

Settings stay per-user in
`HKCU\Software\YogaBatteryTray`: only the last successfully requested ceiling
and hysteresis are recorded, plus the current user's optional Run entry. No
serial numbers, device contents, credentials, or general device inventory are
saved.

## Development

Requirements:

- Windows 11;
- Visual Studio 2022 with C++ Desktop workload and ARM64 build tools;
- Windows SDK;
- CMake 3.24 or newer.

Run non-writing x64 tests:

```powershell
cmake -S . -B build-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-x64 --config Release
ctest --test-dir build-x64 -C Release --output-on-failure
```

The test executable links only the core module. It has no access to the Windows
device writer implementation, cannot open the Qualcomm device, and cannot
request a firmware change. Tests cover ranges, command parsing, ABI structure
sizes, request field sizes, unknown telemetry, signed power, and strict
compatibility decisions through injected fakes.

Cross-build the portable ARM64 executable:

```powershell
cmake -S . -B build-arm64 -G "Visual Studio 17 2022" -A ARM64 -DYOGA_BUILD_TESTS=OFF
cmake --build build-arm64 --config Release
.\scripts\Package-Release.ps1 -BuildDirectory build-arm64 -OutputDirectory dist -Version 1.0.0
```

Version tags matching `v*` run warning-clean x64 tests, cross-build ARM64, and
attach the ZIP plus SHA-256 checksum to a GitHub release.

## Physical validation still required

Automated builds and non-writing tests cannot establish Qualcomm firmware
behavior. Before a supported hardware release, test on a physical Lenovo
machine type `83ED` with BIOS `NHCN62WW` and the exact driver path/hash above.

| Check | Expected result |
| --- | --- |
| Launch unsigned ARM64 portable build | SmartScreen policy warning may appear; app starts after policy permits it and runs without elevation. |
| Live telemetry, AC connected/disconnected | State, percentage, signed W, Wh, and runtime refresh correctly; unavailable fields are not rendered as zero. |
| Compatibility check on the exact machine | Apply is enabled only when all four metadata/hash gates match. |
| Wrong model, BIOS, path, or hash | Apply remains disabled with a reason; status still works; no device handle is opened. |
| Request 80/5 on a battery below 80% | One UAC prompt; driver request completes; charging eventually stops around 80%; no readback claim is shown. |
| Request 100/5 at 80% with AC connected | One UAC prompt; charging resumes and rises above 80%; the display still says last requested. |
| Apply 80/5 while already above 80% | No active discharge is expected; charging remains off until the firmware's restart threshold permits it. |
| One custom combination, such as 90/5 | Experimental warning is shown; range is accepted; behavior is separately observed rather than assumed. |
| Small/invalid/custom hysteresis cases | 1-20 is allowed only below the ceiling; 0, 21, equal/greater values, malformed text, and overflow send no request. |
| UAC cancellation | No second prompt, no device request, and no last-request update. |
| Compatibility changes between tray check and elevation | Elevated re-check fails before opening the device and sends no request. |
| Suspend/resume and adapter/power events | Popup and tray status refresh after the event. |
| Explorer restart | Notification icon is recreated. |
| Popup hidden for more than 5 seconds | Periodic refresh timer is stopped; event-driven refresh and manual Refresh still work. |
| 100%, 125%, 150%, 200% DPI in light/dark mode | Popup is readable, positioned on the active monitor's work area, and controls remain usable. |
| Start with Windows | Default is off; enabling adds only the user's Run entry; disabling removes it. |
| Upgrade, removal, and settings reset | Portable deletion removes the executable; per-user settings persist until explicitly removed from HKCU. |

Do not broaden compatibility by editing a gate or changing the ACL on
`QCOMBATTMGR`. If an exact supported machine behaves unexpectedly, stop using
charge control and follow [SECURITY.md](SECURITY.md).
