# Security

## Supported configuration

Charge control supports only the exact Lenovo 83ED, BIOS `NHCN62WW`, driver
image path, and qcpmicglink SHA-256 documented in [README.md](README.md).
Battery status has no model restriction. A mismatch, unreadable driver, or
hashing failure must disable every Set preset and must not open the Qualcomm
device.

The normal tray runs without elevation. Exactly one user-confirmed elevated
child performs a validated 12-byte request and exits. There is no service,
driver modification, ACL change, privilege bypass, or persistent elevated
process.

The public writer accepts only 40/5, 60/5, 80/5, and 100/5. The normal portable
application is unsigned and remains unelevated until a user-approved Set
action. A permanent trust-once bypass is intentionally not implemented.

## Reporting a vulnerability

Use GitHub's private vulnerability reporting for this repository when it is
available. Otherwise open a minimal issue without exploit details, credentials,
serial numbers, full device dumps, or sensitive registry data. Describe:

- affected version and CPU architecture;
- whether it concerns telemetry, elevation, compatibility gating, packaging,
  settings, or the charge request;
- reproduction steps that do not send an unintended hardware request;
- expected and observed behavior.

Do not publicly post a bypass of the compatibility gates or an arbitrary-device
IOCTL payload. Coordinate disclosure of firmware-facing issues with enough
time for review and a no-write regression test.

## Hardware safety

Stop testing if the supported machine enters an unexpected charging state.
Remove or disable the application's Run entry, exit the tray, and avoid
further charge requests. Do not edit the driver path/hash constants, alter the
device ACL, use this application on a different model/driver, or treat a saved
value as firmware readback.

Physical firmware behavior is not established by compilation, static checks,
emulation, or a successful `DeviceIoControl` return. The manual checks listed
in the README must be performed on supported hardware before relying on a
release.
