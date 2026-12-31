# Known limitations

- Host tests and ESP32 target compilation do not prove physical framing,
  analog accuracy, RTD self-heating, EMC behavior, cable-fault coverage, or
  long-duration reliability. Those remain HIL responsibilities.
- MAX31865 has no device-ID register, hardware RESET pin, or software-reset
  command. `probe()` proves readable register consistency only, and
  `restoreWritableDefaults()` is not a silicon reset.
- If all desired settings are zero (2- or 4-wire, 60 Hz, bias off, both
  thresholds 0), a silent bus that reads zeros looks like the chip.
  `begin()`, `recover()` and every setting call therefore first write AAh
  to the low threshold LSB and read it back. This proves that a chip took a
  write during this call, not which chip it is. The last readback, `probe()`,
  `readConfiguration()`, the threshold reads, both fault detection runs,
  `stop()` and a `readSample()` in `Ready` also expect zeros, so they do not
  notice a chip that is lost after this check. `registerReadbackTest()` does.
  So does a sample read during a conversion, because VBIAS must be on then.
- The driver has one-sample freshness state, not a FIFO or queue. Accurate edge
  timestamps and lossless acquisition require application-owned DRDY capture,
  scheduling, and buffering.
- With DRDY configured, the driver requires a low pin for a fresh result.
  If DRDY stays high for two of the longest conversions, readiness checks and
  reads return `DrdyTimeout`. A latched D2 gives `DeviceFault` instead, also
  after the voltage fault is over, because then the converter had stopped.
  Regular `readSample()` calls move this limit, so a broken pin then stays
  unnoticed.
- `DrdyTimeout` does not tell a broken DRDY line from a chip that restarted or
  is gone. `stop()` and `recover()` both end the wait. `stop()` compares the
  settings in the chip and enters `Fault` if they differ. If only the line is
  broken, the state is `Ready` again, but later reads need the pin. To
  continue without it, call `end()` and then `begin(config)` with DRDY disabled
  in the transport.
- The chip has no sign for a restart. Its result registers then read zero.
  Without DRDY, the read of a conversion that ran during the restart notices
  this, compares the settings, returns `RegisterVerifyFailed` and enters
  `Fault`. Call `recover()` and start again. With DRDY, no result comes. The
  state stays `Converting` and `poll()` returns `DrdyTimeout`. Limit how long
  the application accepts this, then call `stop()` or `recover()`. A `stop()`
  in continuous mode that follows no `DrdyTimeout` does not compare the
  settings. After a voltage fault, `poll()` returns `DeviceFault` and reads no
  result. Then call `recover()` instead of `stop()` if the chip could have
  restarted.
- A restart in `Ready` or before the trigger is not noticed, with or without
  DRDY. The next results look normal, but the thresholds are the power-on
  values, so threshold faults are missing. Call `probe()` before a start, or
  `invalidateDeviceState()` and `recover()`.
- A missing chip is noticed by a result 0000h or 0001h or a fault byte FFh.
  With DRDY and a bus that reads zeros, reads give `DrdyTimeout` first.
  A fault byte 00h looks like "no fault", so `readFaultStatus()` alone does
  not notice such a bus. `probe()` does. One disturbed frame
  changes nothing, but if the comparison is disturbed too, sampling ends in
  `Fault` until `recover()`.
- If the converter resets during a confirmed one-shot with wired DRDY, call
  `recover()`. It checks for the power-on image and restores the desired
  settings without a wait. `stop()` waits until the result is overdue and then
  returns `RegisterVerifyFailed`, if the desired settings are not the
  power-on values.
- If D2 latches after such a reset, `stop()` enables VBIAS to clear the
  latch once the expected conversion interval has passed. That write
  removes the power-on image. `recover()` then has to wait until the result
  is overdue, 111 or 133 ms after the clear.
- Without DRDY, keep intervals between `tick()` or readiness checks below
  2^31 ms (about 24.9 days) to avoid ambiguous clock ordering.
  At 60/50 Hz, allow 56/67 ms for the first conversion and
  19/22 ms after each consumed continuous frame, including an immediate
  read. These guarded delays can skip early conversions. Overruns are
  estimates based on nominal periods. Use wired DRDY to react as soon as
  the converter reports a result. [Sampling freshness](ARCHITECTURE.md)
- A protected-input voltage fault halts ADC updates. D2 can remain latched
  after the physical condition clears. During one-shot cleanup, `stop()`
  can clear the latch and wait another full conversion interval.
- Raw reads covering RTD register 01h or 02h and `dumpRegisters()` can
  acknowledge DRDY high. Raw reads return `Busy` during managed acquisition.
  In `Fault` they show what the bus gives, not that a chip answers.
- Check `SPI.begin()` before binding. Arduino SPI cannot report wire-level
  failure or cancel an in-flight transfer. The [framework lock and transfer](ARDUINO.md)
  can outlast the driver's deadline.
  Register mismatch may be the only visible evidence of a physical bus fault.
- Methods are synchronous, not ISR-safe, and not internally thread-safe. The
  application owns instance serialization and shared-SPI arbitration.
- No task, ISR bridge, queue, logger, retry/recovery loop, persistence layer,
  telemetry, calibration store, or machine-safety policy is included.
- No native ESP-IDF backend/example is bundled. ESP-IDF component metadata
  exposes the neutral core; the application owns and validates all callbacks.
  On ESP32-S3, ESP-IDF 6.0.1 polling can spin before the first SPI clock.
  Frame length cannot bound callback duration. [SDK evidence](ESP_IDF.md)
- Default CVD conversion is limited to -200 to +850 degrees C. Custom domains
  and coefficients are accepted only after analytic derivative/extrema checks
  over the complete domain, plus finite strictly increasing grid and
  selected-RREF representability checks. This validation does not certify a
  nonstandard sensor curve.
- Hardware has only a three-wire compensation bit. Two-wire and four-wire both
  read back with that bit clear, so the driver reports its retained desired
  two/four-wire enum rather than claiming that the register identifies wiring.
- A disconnected RTDIN+ in 3-/4-wire circuits can float and evade reliable
  threshold detection. The documented 10 Mohm RTDIN+-to-BIAS workaround is a
  hardware design choice and needs board-level validation.
- The driver rejects automatic fault detection above 100 µs external RC.
  The data sheet recommends manual timing above that value.
- The [data-sheet audit](DATASHEET_AUDIT.md)
  records conflicting threshold comparisons. The register text and native
  model include equality, while Figure 4 and Tables 10–12 use strict
  comparisons. The [hardware matrix](TESTING.md)
  includes equality at both thresholds.
- `end()` and destruction deliberately perform no I/O. Applications requiring
  a proven normally-off ADC must call bounded `stop()` before releasing the
  transport.
