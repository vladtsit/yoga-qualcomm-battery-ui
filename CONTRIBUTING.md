# Contributing

Keep changes small, native, and safety-focused. This application intentionally
has no runtime dependency beyond Windows.

Before submitting a change:

1. Run the warning-clean x64 build and CTest suite in the README.
2. Cross-build ARM64 with the Visual Studio 2022 generator.
3. Keep test binaries free of `windows_services.cpp` and any device-writer
   implementation.
4. Do not weaken or parameterize the model, BIOS, driver-image, driver-hash,
   device path, IOCTL, or 12-byte request gates.
5. Treat every missing Windows reading as unavailable, never as zero.
6. Label requested values as last requested; do not imply firmware readback.
7. Document any physical hardware validation actually performed.

Do not add an installer, resident service, telemetry upload, driver, or
privilege bypass to the first-release architecture. New firmware values or
hardware compatibility require independent analysis and a documented physical
test plan.

Use the included `.editorconfig` and keep public interfaces testable through
injected registry, file, telemetry, and device boundaries.
