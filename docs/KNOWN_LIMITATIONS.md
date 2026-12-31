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
  write during this call, not which chip it is. A chip that is lost after
  this check stays unnoticed: the last readback, `probe()` and
  `readConfiguration()` also expect zeros.
- The driver has one-sample freshness state, not a FIFO or queue. Accurate edge
  timestamps and lossless acquisition require application-owned DRDY capture,
  scheduling, and buffering.
- With DRDY configured, the driver requires a low pin for a fresh result.
  If DRDY stays high, an ordinary `poll()` returns `NoData` and a blocking
  wait can return `DrdyTimeout`. After the expected conversion interval, a
  FAULT_STATUS check can instead report `DeviceFault` for latched D2.
- If a confirmed one-shot finishes but DRDY stays high at the host,
  `recover()` times out. After the line is repaired, an unread result
  holds DRDY low. Retry `recover()` to discard it. If the line cannot be
  restored, `invalidateDeviceState()` and then `recover()` return to `Ready`,
  but later reads need the pin again. To continue without it, call `end()`
  and then `begin(config)` with DRDY disabled in the transport.
- The chip has no sign for a restart. In continuous mode the state then stays
  `Converting`. With DRDY, `poll()` returns `NoData` without end. Without DRDY
  it returns `ConversionOutOfRange`, because the result registers read zero.
  Limit how long the application accepts this, then call
  `invalidateDeviceState()` and `recover()`.
- If the converter resets during a confirmed one-shot with wired DRDY,
  `poll()`, `readSingle()` and `stop()` do not detect the reset. With DRDY high
  and D2 clear, `stop()` returns `OperationTimeout`. Call `recover()` before
  `stop()` to check for the power-on image and restore the desired settings.
- If D2 latches after such a reset, `stop()` enables VBIAS to clear the
  latch once the expected conversion interval has passed. That write
  removes the power-on image. Recovery then times out even after the
  voltage fault clears. Call `invalidateDeviceState()` and then `recover()`.
  If `stop()` returned before the write, `recover()` can still recognize
  the reset.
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
  acknowledge DRDY high. These diagnostics require `Ready` and return
  `Busy` during managed acquisition.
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
