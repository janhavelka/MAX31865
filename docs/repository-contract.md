# Repository contract

## Layout

- `include/MAX31865/`: installed framework-neutral public API plus the guarded
  Arduino adapter header.
- `src/MAX31865.cpp`: managed synchronous state machine.
- `src/MAX31865_Protocol.cpp`: canonical protocol codec.
- `src/platform/arduino/`: Arduino-only borrowed transport adapter.
- `examples/01_basic_bringup` through `examples/06_diagnostic_cli`: focused
  Arduino consumers.
- `examples/common/`: example-only board/status helpers and the diagnostic
  console; not installed API. `testkit/` in it is a copied shared part, and
  `tools/testkit/check_copy.py` checks that nobody changed the copy.
- `test/`: native model, protocol, deadline, fault, conversion, API, Arduino
  backend, and consumer-neutral firmware-owner fixture tests.
- `tools/` and `scripts/`: reproducible validation/version helpers.
  `tools/run_max31865_hil.py` is the plan of the board test, `tools/testkit/`
  the copied runner behind it.
- `docs/hil/`: example of a bench file and results of board runs.
- `tools/package_manifest.txt`: sorted list of expected package paths.
- `CMakeLists.txt` and `idf_component.yml`: core-only ESP-IDF component metadata.

`library.json` is the version source of truth. `Version.h` is generated and must
not be edited directly. Public includes must not depend on repository-relative
private headers. Package validation requires the source groups and archive to
match the manifest exactly, rejects unsafe archive member types/paths, and
builds clean native plus installed Arduino consumers, including the diagnostic
console, copied with `examples/common`, on ESP32-S2/S3.

## Core contract

- caller-owned SPI and pins; no global bus or board defaults in library code;
- borrowed callback lifetime and explicit external serialization;
- bounded synchronous operations and no hidden retry/recovery;
- explicit `begin`, `tick`, `stop`, and zero-I/O `end` lifecycle;
- status-returning fallible APIs and zero-I/O passive health;
- desired/observed register-image verification;
- one-sample freshness, typed MAX31865 fault handling, and CVD conversion;
- no library logging, task, queue, ISR bridge, or steady-state allocation.

## Example contract

All examples share the board settings, the first five also fixed-buffer status
formatting. The diagnostic console has a command for every public function of
the driver. It is tested on the PC together with driver and device model.
Examples use finite timeouts passed to the operation or configured at
`begin()`, check driver status and avoid dynamic `String` processing. None
waits for a serial monitor without a limit.

## External owner contract

The application-owned integration fixture publishes a fixed, trivially
copyable `FirmwareRtdSample` rather than exposing the driver or transport to
downstream consumers. Its instance mutex, shared-SPI arbiter, outer deadlines,
publication decision, status mapping, and explicit recovery policy remain test
consumer code. Static validation prevents those `Firmware*` types or ownership
policies from leaking into the core.

## Change acceptance

A public behavior change updates Doxygen, README/guides, examples, native
tests, and CHANGELOG together. Register/timing changes cite the current official
data sheet. Release acceptance requires strict native gates, both sanitizer
runs, ESP32-S2/S3 builds for all examples, package-consumer checks, warning-clean
Doxygen, and explicit acceptance of dated evidence for the
[required HIL matrix](TESTING.md).
