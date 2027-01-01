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
- Arduino adapter and six ESP32-S2/S3 examples, including a diagnostic console
  with a command for every public function, bounded jobs and records for a
  program.
- Core-only ESP-IDF component and an [SDK polling audit](https://github.com/janhavelka/MAX31865/blob/main/docs/ESP_IDF.md#esp-idf-601-polling-audit)
  documenting why the proposed native adapter remains archived.
- `invalidateDeviceState()` tells the driver that the chip could have
  restarted. It needs no transfer. `recover()` then restores the settings and
  waits only as long as a one-shot could still run.
- `MAX31865BeginConfig::clockResolutionMs` for clocks that step by more than
  1 ms, for example a 100 Hz tick count. Conversion waits are rounded up to
  whole steps plus one step. The default is 1 ms with the same waits as before.
- `MAX31865_SAMPLE_FLAG_MAY_BE_OLD` marks every frame from `readSample()`,
  which checks no readiness.
- `readRegister()`, `readRegisters()` and `dumpRegisters()` also work in
  `Fault`, to find the cause. They change neither the state nor the trust in
  the settings. Writes stay closed until `recover()`.
- `desiredConfiguration()` returns the settings that `recover()` writes. It
  needs no transfer and works in every state.
- The API overview shows how to read other resistors and thermistors, and the
  limitations say what a chip restart looks like in continuous mode.
- `MAX31865.h` states the longest time of a call and has one table with the
  effect of every call on the chip. The data-sheet audit lists every chip
  function with its call. Checks keep both tables complete.
- Native device model, transport failure injection, public API and
  integration tests, sanitizer builds and installed-package checks.

### Changed

- The application selects pins, wire mode, notch and fitted component values
  and owns scheduling, serialization and recovery policy.
- Settings reads skip RTD registers. Immediate reads and full dumps can
  acknowledge DRDY.
- Example 06 has a new console. It is a copy of a shared part, and its commands
  are tested on the PC together with driver and device model. Its pins and
  components are now in `examples/common/BoardConfig.h`, `DiagnosticConfig.h`
  is gone. The [command list](https://github.com/janhavelka/MAX31865/blob/main/README.md#commands-of-the-diagnostic-console)
  is made from the program. Scripts for the old console need a change:
  - A program sends `@<request> <boot> <command> *<crc32>` and gets `@R1`
    lines. `format` and the `REC`, `COMMAND_BEGIN`, `COMMAND_END`, `JOB_BEGIN`
    and `JOB_END` lines are gone.
  - `read` makes a new conversion, or waits for the next result while the chip
    measures. `latest` reads the last value again, as `read` did. `read` also
    replaces `wait` and `one`.
  - `probe` only says a difference and no longer puts the driver into `Fault`.
    `driver probe` is the old command. After a restart of the chip `probe` ends
    with `ProbeMismatch`.
  - `settings` shows the settings that the driver wants, without a transfer.
    `config` reads the chip, `driver config` is the old command.
  - `init` (or `begin`) also works while the driver is started. `recover` also
    ends a job and starts the driver after `end`.
  - No command needs `confirm`, a last word `confirm` is ignored.
  - `stream <count> <pause>`: `count` is the number of reads, not of good
    results, and the second number is a pause between them.
  - `stop` no longer ends a job, use `cancel`. During a job `stop` and `ready`
    are refused with `BUSY`.
  - A sample no longer shows the raw register, its flags (also "may be old"),
    the channel and the times `read_us` and `ready_us`. `ready` no longer says
    if DRDY or the time decided.
  - `status` replaces `state` and `job`. It names the job, but no longer shows
    its attempts, good and failed samples. `health` shows the counters of the
    driver, `stats reset` replaces `counters clear`. `telemetry` and the own SPI
    counters of the console are gone.
  - `rtd <rref> <r0> <tau_us>` and `rtd range <min_c> <max_c>` replace
    `rtd set`, `settings` replaces `rtd get`, `cvd` replaces `cvd set`. All
    three show the new values of the thresholds.
  - `thresholds raw|ohm|c <low> <high>` replaces `thresholds set`, `config` and
    `driver thresholds` replace `thresholds get`. `convert ohm` and `convert c`
    replace `convert resistance` and `convert temperature`. `selftest` replaces
    `reg test`.
  - `timeout` is the only limit, `recover`, `one` and `wait` take no own one.
  - `010` is ten, not eight. Only `cvd` takes a number such as `3.9e-3`.
  - New: `config`, `flags` (alias `faults`), `latest`, `timing`, `invalidate`,
    `apply`, `wire <wires> <notch>`, `result`, `color` and `selftest`. `rtd`,
    `offline` and `timeout` without an argument show their values.
- `tools/run_max31865_hil.py` is new, with a plan of the tests for a shared
  runner in `tools/testkit/`. It needs a bench file (`--bench`), compares the
  commit of the firmware, tests all settings, thresholds, jobs and refusals, and
  puts every setting back. `--full` replaces the `--include-...` options,
  `--soak-seconds` the counts, `hil_logs/` the folder `.pio/hil_logs/`. CI runs
  the plan against the console on the PC, and with faults that it must find.
- The examples no longer wait for `Serial`. On the ESP32-S2 it stays false while
  RTS is off. The examples 01 to 05 wait 2 s before the first line. The monitor
  settings switch RTS off, and DTR on only for the ESP32-S2.
- The [Arduino quick start](https://github.com/janhavelka/MAX31865/blob/main/README.md)
  distinguishes register checks from temperature readings. The guides
  explain the examples' 1000 µs filter RC, the driver's 100 µs automatic
  fault-cycle cutoff and how to stop acquisition before unbinding.
- Bus lock errors no longer count towards `OFFLINE`, because nothing reached
  the chip. `DeviceFault` now clears the failures in a row instead of adding
  one, because its transfers were good. `trackedSuccessCount` and `lastOkMs`
  include such calls.
- A missing chip now gives `RegisterVerifyFailed` and ends in `Fault`, which is
  `OFFLINE`. Without DRDY this is also true for a chip that restarted during a
  conversion. The application must then call `recover()` and start again.
  Before, reads returned `DeviceFault` or `ConversionOutOfRange` for as long as
  the chip was gone, and the state stayed `Ready` or `Converting`. The driver
  compares the settings only after a result 0000h or 0001h or a fault byte FFh,
  so other reads send the same frames as before. With wired DRDY and a line
  that reads zeros, the read ends with `DrdyTimeout` and `stop()` then notices
  the missing chip. `begin()` and `recover()` also return
  `RegisterVerifyFailed` for a line that stays high. A restart in `Ready` or
  before the trigger is still not noticed, with or without DRDY: the next
  conversions run with the power-on thresholds. Call `probe()` before a start,
  or `invalidateDeviceState()` and `recover()`.

### Fixed

- With wired DRDY, `poll()` and `dataReady()` returned no error for as long as
  the pin stayed high. They now return `DrdyTimeout` after two of the longest
  conversions plus one clock step, for example 111 ms after the start of a
  60 Hz one-shot. Blocking reads end there too. A voltage fault that stops the
  converter still gives `DeviceFault`.
- `stop()` and `recover()` no longer time out if a one-shot ends without a low
  DRDY. After a `DrdyTimeout`, `stop()` compares the settings in the chip and
  enters `Fault` if the chip lost them.
- A call that fails and then also misses its limit returns the first error, for
  example `SpiTransferFailed` or `BusLockTimeout`. It returned
  `OperationTimeout`. The timeout still counts in `operationTimeoutCount`.
- A clock reading up to 60 s older than the start of a call counts as no
  progress. It ended the call with `OperationTimeout` before.
- `poll()`, `readSingle()`, `stop()` and `recover()` end the wait for a
  conversion also if they come 25 days or more after the start, or after the
  clock was set back by more than 60 s. They could wait until the clock caught
  up, for up to 25 days. After such a large step back the wait can end too
  early.
- Every FAULT_STATUS read that shows a fault now counts in the fault
  observation counters, except raw register reads and `probe()`. Readiness
  checks counted only voltage faults, and `stop()` missed its second read. A
  result with D0 set counts also if the fault status read failed. Without DRDY
  a faulted conversion can now count twice, in the check and in the sample
  read.
- `lastFaultStatus` and the `detail` of `DeviceFault` hold only the documented
  bits D7:D2, also when the driver resolves a one-shot that it found running.
- The Arduino adapter no longer lets the framework read up to three bytes
  behind the transmit frame. The sent bytes were and are the same.
- A bus that reads only zeros no longer gives `Ready` if all desired settings
  are zero (2- or 4-wire, 60 Hz, bias off, both thresholds 0). `begin()`,
  `recover()` and setting calls then first write AAh to the low threshold
  LSB and read it back. A good chip with these settings still starts.
  `registerReadbackTest()` ends in `Fault` on such a bus.
- A `stop()` that discarded a one-shot but could not write the idle CONFIG now
  ends in `Fault`. It stayed in `Converting`, and a later `readSample()` could
  report `Ready` with VBIAS still on. Call `recover()` instead of `stop()`.
- `begin()` and `recover()` wait 67 ms for a running one-shot that uses the
  50 Hz notch, also if the desired notch is 60 Hz. After 56 ms the conversion
  could still run when the driver reported `Ready`.
- `readConfiguration()` and the three `readFaultThresholds*()` calls enter
  `Fault` if the live settings differ from the desired ones. They still return
  the live values with `Ok`. Before, the next conversion could run with reset
  thresholds.
- `recover()` can restore the desired settings after a converter reset
  interrupts a one-shot with wired DRDY. It checks the power-on image twice
  so one corrupt CONFIG read cannot abandon a live conversion. It publishes
  no sample.
- The timing check now catches a missing callback even when the other
  expected timing calls are still present in the same file.
- All six Arduino examples check SPI startup before binding. If it fails,
  the diagnostic console remains available for local inspection.
- The console runs nothing if a line has a zero byte, a wrong character or a
  word too many. A zero byte ended the line, and the part before it ran.
- Output that the USB port did not take is marked, and `result` repeats the end
  of the last command. Before, nobody could see that lines were missing.
- A record never starts behind an open prompt. Command numbers no longer stop
  at 4294967295, and a job ends after 24 h at the latest.
- The ESP32-S2/S3 adapter registers CS before preloading it high and
  completes a partial scheduler tick when a settling sleep returns early.
  Split waits recheck the operation deadline before the remaining delay.
- Continuous reads without DRDY no longer publish one conversion twice.
  At 60/50 Hz, the first wait is 56/67 ms. Consuming a frame starts a
  19/22 ms guard, including after an immediate read or a committed timeout.
- Without DRDY, continuous overrun estimates follow the nominal 18/21 ms
  cadence until software observes voltage fault D2. The first observed
  clear restarts the full first interval.
- SPI, readiness and normal cleanup share a finite deadline. Late frames
  preserve caller outputs. Uncertain RTD transfer completion or loss of
  CS control can require explicit recovery.
- Conversion starts flush stale RTD data. One-shot reads restore idle bias
  before returning to `Ready`. A readiness timeout can leave the result armed.
- Fault cycles clear old latches and honor both manual waits and external
  settling. Threshold verification ignores the undefined low bit.
- Callendar–Van Dusen conversion checks the configured domain, including
  endpoints and custom curves with zero-valued polynomial terms.
- `probe()` checks register consistency without changing counters or
  last-operation status. A mismatch can still put the driver in `Fault`.

### Removed

- Legacy boolean error APIs, driver-owned platform resources and reset
  operations unsupported by the device.
- Redundant private register storage and conversion state. Rebuild consumers
  with matching headers and sources after the driver layout change.
- Duplicate deadline and fault-cycle cleanup paths, redundant CLI flags
  and test-model state, and unused Arduino stub functions.
- Obsolete FreeRTOS test stubs, the separate Unity test entry point and
  completed work instructions. The [audit index](https://github.com/janhavelka/MAX31865/blob/main/docs/README.md#audit-findings)
  retains the integration decisions and outstanding hardware requirements.
