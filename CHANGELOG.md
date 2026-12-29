# Changelog

This project follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/)
and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

`1.0.0` is the planned first release. No project version has been published or
validated on real MAX31865 hardware. These changes remain unreleased until the
required HIL matrix passes, its real-hardware results are accepted, and
publication is explicitly authorized.

### Added

- Synchronous C++17 driver with application-owned SPI, GPIO, clocks and
  optional bus arbitration. The core exposes explicit operation status,
  passive health, saturating counters and manual recovery.
- One-shot and continuous acquisition with optional DRDY, 2-/3-/4-wire
  selection, 50/60 Hz filtering, idle bias control and typed register access.
- PT100, PT1000 and custom RTD scaling, bounded Callendar–Van Dusen
  conversion, raw/ohm/temperature thresholds and automatic and manual
  fault detection.
- Arduino adapter and six ESP32-S2/S3 examples, including a standalone
  diagnostic CLI with bounded jobs and machine-readable records.
- Core-only ESP-IDF component and an [SDK polling audit](https://github.com/janhavelka/MAX31865/blob/main/docs/ESP_IDF.md#esp-idf-601-polling-audit)
  documenting why the proposed native adapter remains archived.
- Native device model, transport failure injection, public API and
  integration tests, sanitizer builds, installed-package checks and an
  offline-tested serial evidence collector.

### Changed

- Applications select pins, wire mode, notch and fitted component values.
  They own scheduling, serialization, retries and recovery policy.
- Settings reads avoid RTD registers. Immediate reads and full dumps can
  acknowledge DRDY. CLI wiring output reports the startup configuration.
- Consolidated the integration guides, timing guidance and audit decisions.
  The Arduino quick start now takes a measurement and checks its status.

### Fixed

- On ESP32-S2/S3 the Arduino adapter now registers CS as a GPIO before
  preloading it high. It also completes the missing fraction of a scheduler
  tick when an early wake would shorten a settling delay.
- Split settling waits now recheck the operation deadline after sleep
  before starting the remaining microsecond delay.
- A late continuous read without DRDY could publish one conversion twice.
  At 60/50 Hz the first wait is 56/67 ms. Each consumed RTD frame starts
  a 19/22 ms guard, even after an immediate read or a committed timeout.
  Overrun estimates retain the original cadence.
- Voltage-fault handling accounts for elapsed periods through the first
  observed D2 halt, freezes the estimate during the halt and restarts the
  full first interval on the first observed clear.
- SPI, readiness and cleanup share a finite deadline. Ambiguous transfers
  and lost CS control require explicit recovery. Late frames preserve
  caller outputs, and cleanup retains the original failure and timeout evidence.
- Conversion starts flush stale RTD data. One-shot reads restore idle bias
  before returning to `Ready`. A readiness timeout leaves the result armed.
- Fault cycles clear old latches, enforce the automatic-cycle RC limit and
  wait for both manual step-1 phases and external settling. Threshold
  verification ignores the undefined low bit.
- Callendar–Van Dusen conversion checks the configured domain, including
  endpoints and custom curves with zero-valued polynomial terms.
- `probe()` checks register consistency without writing thresholds or
  changing counters and last-operation status.

### Removed

- Legacy boolean error APIs, driver-owned platform resources and reset
  operations unsupported by the device.
- Unused private register storage and duplicate conversion state. The public
  API is unchanged. Rebuild consumers with the matching headers and sources
  because the driver object's layout changed.
- Obsolete FreeRTOS test stubs and the separate Unity test entry point.
  The native suite includes the startup and pre-initialization checks.
- Completed work instructions and obsolete native integration plans. The
  [audit decisions](https://github.com/janhavelka/MAX31865/blob/main/docs/README.md#audit-findings)
  retain the evidence and outstanding hardware requirements.
