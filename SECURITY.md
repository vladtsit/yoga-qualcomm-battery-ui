# Security

## Supported configuration and privilege model

Charge control supports only Lenovo 83ED, BIOS `NHCN62WW`, the exact
`qcpmicglink` image path, and the analyzed SHA-256 documented in
[README.md](README.md). The only public commands are 40/5, 60/5, 80/5, and
100/5. A compatibility mismatch disables writing and prevents the device from
being opened.

The standalone manifest requests administrator elevation at startup. The
process checks its token again before every write and fails closed if elevation
is absent. There is no unelevated fallback, hidden writer child, relaunch, or
runtime command-line input. This whole-process elevation is intentionally less
least-privilege than a split tray/writer design; it is used to remove repeated
UAC prompts while retaining a very small allowlisted write API.

An unsigned portable executable is not permanently trusted. If a future
installer provides a signed Program Files binary and a privileged broker or
scheduled task, signing and secure task/service ACLs must be prerequisites.

## Reporting a vulnerability

Use GitHub private vulnerability reporting when available. Otherwise open a
minimal issue without exploit details, credentials, serial numbers, full
registry dumps, or sensitive device data. Do not publicly post an arbitrary
device payload or a compatibility-gate bypass.

Describe the version, CPU architecture, affected stage, and non-writing
reproduction. Coordinate firmware-facing disclosure with enough time for review
and a no-write regression test.

## Hardware safety

There is no firmware readback. A successful `DeviceIoControl` means only that
the driver completed the request. Stop if the supported machine exhibits
unexpected charging behavior, avoid further charge requests, and review the
physical validation matrix. Do not edit compatibility constants, change the
device ACL, or use the application on another model or driver.
