# API overview

## Public headers

- `MAX31865/MAX31865.h`: synchronous driver and complete public operations.
- `MAX31865/Config.h`: device, RTD, threshold, begin, settings, and probe types.
- `MAX31865/Status.h`: statuses, lifecycle, sample flags, faults, and health.
- `MAX31865/Transport.h`: framework-neutral borrowed callback contract.
- `MAX31865/ArduinoBackend.h`: guarded Arduino-only adapter.
- `MAX31865/Protocol.h`: canonical frame codecs for diagnostics and tests.
- `MAX31865/CommandTable.h`: audited register, bit, and timing constants.
- `MAX31865/Version.h`: generated stable semantic-version constants.

The core public path does not include Arduino, ESP-IDF, FreeRTOS, or SPI host
types. `ArduinoBackend.h` is visible only for Arduino builds.

## Construction and lifecycle

`MAX31865` is noncopyable and nonmovable. Construction performs no callback.
`begin(MAX31865BeginConfig)` copies a callback table and desired configuration,
but borrows the transport context. The driver does not own or initialize the
SPI host. `end()` and destruction are zero-I/O and do not attempt cleanup; call
bounded `stop()` explicitly while the transport is still valid when normally-off
hardware state is required.

An optional `powerReadyDelayMs` is a single begin-only sleep. It runs before
`defaultOperationTimeoutMs` starts. Budget for both when calling `begin()`.
The driver checks deadlines at callback boundaries and cannot preempt
platform calls. See the [deadline model](ARCHITECTURE.md).
Every nonzero public operation timeout must be at most `INT32_MAX`
milliseconds; this keeps all deadline comparisons unambiguous across unsigned
millisecond-counter wraparound.

An armed one-shot cannot be cancelled by a later CONFIG write. `stop()` waits
for completion, discards the result and restores the normally-off CONFIG.
Allow for the remaining conversion time, the 1 ms clock guard without DRDY,
and bus and cleanup time. A readiness timeout leaves the conversion armed.
Use `readSingle()` to finish it or `stop()` to discard it. After a
`DrdyTimeout`, `stop()` compares the settings in the chip and enters `Fault`
if they differ. A D2 voltage fault
can halt conversion. Once the physical condition clears, `stop()` or
`recover()` can clear a latched D2 and wait a full conversion interval again.
If `stop()` discarded the result but could not write the idle CONFIG, the
driver enters `Fault`, because VBIAS can still be on. Call `recover()`.

`begin()` and `recover()` can find a one-shot that they did not start, for
example after an application restart. They wait 67 ms if the notch bit in the
chip or the desired setting selects 50 Hz, otherwise 56 ms.

If the converter resets during a confirmed one-shot with wired DRDY, use
`recover()` before `stop()`. Recovery skips the wait only if two consecutive
reads show CONFIG 00h, high threshold FFFFh and low threshold 0000h.
It ignores D0 of each threshold LSB. See the
[recovery limitations](KNOWN_LIMITATIONS.md).

`invalidateDeviceState()` is for a chip that restarted, or could have. It
makes no callback, enters `Fault` and drops the cached fault status. Follow it
with `recover()`. If a one-shot was armed, recovery always waits until it would
be over, because the chip could still be converting.

The lifecycle states are `Uninitialized`, `Ready`, `Converting` and
`Fault`. A loss of CS control, a configuration mismatch or an RTD transfer
with uncertain completion can put the driver in `Fault`. Use
`recover(timeoutMs)` to reapply the desired image and return to `Ready`
with acquisition disarmed. Recovery preserves lifetime counters and publishes
no sample. Start a new conversion explicitly. The MAX31865 has no device-ID
register, reset pin or software-reset command.

## Status and health

Every fallible method returns:

```cpp
struct MAX31865Status {
  MAX31865Error code;
  const char* msg; // Static storage only.
  int32_t detail;
};
```

Validation failures, `NoData`, and an ordinary high DRDY observation do not
count as transport failures. One public operation records at most one tracked
success or failure. A successful SPI check of FAULT_STATUS can clear a failure
streak even when `poll()` returns `NoData`. `BusLockTimeout` and
`BusLockFailed` neither count nor clear the streak, because nothing reached
the chip. `DeviceFault` clears it, because the transfers were good. Failed
transfers, timeouts and `RegisterVerifyFailed` count, because a missing SPI
chip shows as a wrong read-back. The zero-I/O `health()` snapshot
includes lifecycle, passive health (`UNINIT`, `READY`, `DEGRADED`, `OFFLINE`),
`configurationKnown`, saturating counters, last status, faults and timestamps
with validity flags.

`probe(out)` reads CONFIG, both thresholds and FAULT_STATUS in `Ready` or
`Fault`. It preserves counters and `lastOperationStatus()`. On `ProbeMismatch`
it returns the observed values with `configurationMatches == false`, marks
configuration unknown and enters `Fault` (`OFFLINE`). A matching image
cannot identify the chip or clear a previous lifecycle fault.

## Configuration

Use `max31865DefaultBeginConfig()` and replace every board-specific value:

- `transport`: complete borrowed callback table.
- `initialDeviceConfig`: wire mode, 50/60 Hz notch, idle VBIAS, raw thresholds.
- `rtd`: measured RREF, RTD R0, coefficients, fitted input RC, conversion domain.
- `powerReadyDelayMs`: optional begin-only delay outside the protocol deadline.
- `defaultOperationTimeoutMs`: protocol budget for `begin()` and I/O calls
  that omit the timeout.
- `offlineThreshold`: nonzero passive-health failure streak threshold.
- `clockResolutionMs`: step of the `nowMs` clock, 1 to 1000 ms. Zero counts
  as 1. A FreeRTOS tick count at 100 Hz needs 10. Conversion waits last the
  time rounded up to whole steps plus one step. Use time limits longer than one
  step, and for a blocking one-shot the VBIAS settling time (10.5 RC plus
  1 ms), its wait and two steps.

The default PT100 profile uses the [MAX31865 data-sheet coefficients](DATASHEET_AUDIT.md),
400 ohm RREF and a -200 to +850 degree C domain. PT1000 typically uses a
4 kohm RREF. Custom positive R0 is supported.
The configured curve must be finite, strictly increasing in its domain, and
stay at or below `32767/32768 * RREF`. The recommended RREF range
validated by the driver is 350 ohm to 10 kohm.

Typed configuration operations are Ready-only. A partial or ambiguous write
cannot silently commit a new desired image: observed state becomes uncertain,
the lifecycle enters `Fault`, and application policy explicitly chooses
`recover()` or `end()`.

Only three-wire compensation has a device CONFIG bit. Two-wire and four-wire
both encode that bit clear and differ primarily in physical routing; the driver
retains the requested two/four-wire enum in its desired local image because a
register read cannot distinguish them.

### Other resistors and thermistors

The chip measures any resistor up to RREF (Rev. 3, pp. 10-11). For a sensor
without a platinum curve, set a straight line over the whole range and use only
`resistanceOhms`. The application then calculates the temperature.

```cpp
config.rtd.referenceResistorOhms = 10000.0F;  // Your RREF.
config.rtd.nominalResistanceOhms = 5000.0F;   // Half of RREF.
config.rtd.coefficients = {0.005F, 0.0F, 0.0F};
config.rtd.minimumTemperatureC = -200.0F;
config.rtd.maximumTemperatureC = 199.98F;
```

`temperatureC` has no meaning with this line. Set thresholds with
`setFaultThresholdsResistance()`. The resistance of an NTC falls with
temperature, so its high threshold is the cold limit.

## Sampling

`startContinuous(timeoutMs)` clears stale faults, enables VBIAS, waits the
configured input-filter settling interval, reads RTD data to acknowledge a
possibly stale DRDY indication, and starts continuous conversion. The first
result uses the one-shot maximum; later periods use the continuous maximum.

`tick(nowMs)` advances elapsed-time readiness and overrun bookkeeping without
callbacks. Without DRDY, keep intervals between calls to `tick()` or readiness
checks below 2^31 ms (about 24.9 days) during acquisition.

`triggerSingleConversion(timeoutMs)` arms one conversion. `poll(out)` checks
once and consumes a fresh result in one-shot or continuous mode. It returns
`NoData` if nothing is armed or the result is still pending. `readSingle()`
requires an armed conversion and waits for it. With `timeoutMs == 0` it checks
once without sleeping and returns `NoData` if the result is still pending.
Both methods restore idle VBIAS after consuming a one-shot.
`readOneShot()` triggers, waits, reads, and restores the desired idle VBIAS
state under one whole-operation deadline.

With a DRDY capability, the active-low pin is readiness-authoritative. A high
level remains not ready after the maximum; the driver does not replace it with
an elapsed guess. At or after that horizon, a FAULT_STATUS read can identify
a latched D2 voltage fault. Otherwise the wait ends with `DrdyTimeout` after
two of the longest conversions plus one clock step. With a 1 ms clock:

| Counted from | 60 Hz | 50 Hz |
| --- | --- | --- |
| start of a one-shot | 111 ms | 133 ms |
| `startContinuous()` | 74 ms | 88 ms |
| last read result in continuous mode | 37 ms | 43 ms |

Then call `stop()` or `recover()` before the next start. A shorter `timeoutMs`
of a blocking read also gives `DrdyTimeout`, but the conversion can go on.
Without DRDY, the first deadline is 56 ms at 60 Hz or 67 ms at 50 Hz.
Continuous `dataReady()`, `poll()` and `readSingle()` also require a
19 ms or 22 ms gap respectively after the last consumed RTD frame. Both
deadlines include a 1 ms clock guard. While waiting, an ordinary readiness
check yields false and a nonblocking sample request yields `NoData`.
The fixed 18/21 ms cadence still drives the overrun estimate. See
[sampling freshness](ARCHITECTURE.md).

`readSample()` reads the buffered RTD registers immediately and can repeat
an older result. Its samples carry `MAX31865_SAMPLE_FLAG_MAY_BE_OLD`.
The call is rejected during an armed one-shot. In continuous mode without
DRDY it restarts the guard, even before the first deadline. Frequent
immediate reads can therefore postpone fresh reads indefinitely.
An acknowledged frame that times out also restarts the guard, even though
the caller receives no sample.

A successful sample has `FRAME_VALID` and `DATA_VALID`. A faulted RTD frame may
commit frame and decoded-fault evidence while returning `DeviceFault`; its
temperature is not marked data-valid. Optional channel and ready-timestamp
metadata are supplied through `MAX31865ReadOptions`.

If the chip is missing or, without DRDY, restarted during the conversion, a
read returns `RegisterVerifyFailed` and enters `Fault`. Call `recover()`, then
start again. The driver notices this by a result 0000h or 0001h or a fault byte
FFh and compares the settings only then, so a normal read sends no extra frame.

A restart in `Ready` or before the trigger is not noticed, with or without
DRDY. The next results look normal, but the thresholds are the power-on values.
Call `probe()` before a start, or `invalidateDeviceState()` and `recover()`.

## Faults and thresholds

The typed API decodes high/low thresholds, REFIN high/low, RTDIN low, and
over/undervoltage. Fresh fault cycles clear old latches first. A manual cycle
waits 200 us for both internal step-1 phases, then at least `5 * external RC`,
issues step 2, waits another 200 us and checks CONFIG D3:D2 for completion.
The driver rejects automatic detection before I/O for configured RC above
100 us. The [data-sheet audit](DATASHEET_AUDIT.md) explains the timing.

Thresholds can be set/read as 15-bit code, resistance, or temperature. Values
are encoded left-shifted in the two threshold registers. Threshold LSB D0 is
documented don't-care; readback verification compares only its defined D7:D1.
The register prose describes a high fault at or above the high threshold and a
low fault at or below the low threshold. Do not build a safety boundary around
a single threshold-code edge without hardware verification.

## Register diagnostics

Raw access is for diagnostics. `readRegister()`, `readRegisters()` and
`dumpRegisters()` work in `Ready` and in `Fault`. They change neither the state
nor `configurationKnown`. To compare the chip with the wanted settings, read
00h and 03h to 06h and compare them with `desiredConfiguration()`, which needs
no transfer and works in every state. Ignore D0 of each threshold LSB. All
writes are Ready-only. Raw CONFIG writes reject automatic conversion (D6),
one-shot (D5), fault detection (D3:D2) and fault clear (D1). Use typed
operations for those actions.
`restoreWritableDefaults()` restores the defined writable fields to their
power-on values and requests a fault clear. Threshold LSB D0 can differ
from the power-on byte. A persistent voltage fault can reassert D2.

Reading RTD addresses 01h/02h is the documented DRDY-high acknowledgement.
Consequently, `dumpRegisters()` consumes a pending readiness indication, and
raw reads return `Busy` during a conversion. `readConfiguration()` is Ready-only
and avoids that side effect by reading CONFIG and
threshold registers in separate transactions. It returns the live values with
`Ok`. If they differ from the desired settings, for example after a chip reset,
it also enters `Fault`, so no conversion starts with the wrong thresholds.
The three `readFaultThresholds*()` calls do the same for the thresholds.
`recover()` restores the desired settings. `registerReadbackTest()` is
destructive to one threshold byte during the test and restores/verifies the
desired image before success.

## Conversion helpers

All helpers return a status and preserve output on failure:

- `codeToRatio()` and `codeToResistance()`
- `resistanceToCode()` and `resistanceToTemperature()`
- `temperatureToResistance()` and `temperatureToCode()`

The Callendar-Van Dusen forward function uses the C coefficient below
0 degrees C and the A/B branch at and above 0 degrees C. Resistance inversion
uses fixed-count bisection over the configured finite domain.
