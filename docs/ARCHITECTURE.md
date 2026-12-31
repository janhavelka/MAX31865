# Architecture and ownership

```text
application owner context
  -> optional guarded Arduino backend or custom platform adapter
  -> borrowed MAX31865Transport callbacks
  -> synchronous MAX31865 state machine
  -> canonical MAX31865 protocol codec
```

## Ownership boundary

The application owns physical wiring, SPI host/device setup, clock choice,
resource lifetime, driver-instance and shared-bus serialization, scheduling,
retries, recovery decisions, logging, telemetry, persistence, and safety
policy. The core owns one chip-level operation at a time: manual CS framing,
bounded transport sessions, register images, conversion/fault timing, sample
freshness, conversion math, lifecycle, and passive health.

Transport callbacks are borrowed and perform exactly one attempt. They must not
retry, recover, re-enter the same driver, or retain frame-buffer pointers after
return. The callback table is copied, while `user` and every reachable resource
must remain alive until `end()` or destruction. The core has no framework
headers, task, queue, logger, ISR bridge, or steady-state allocation.

## Serialization

Driver methods are not internally thread-safe. One owner context may call an
instance directly. Multiple contexts require an application-owned instance
mutex around each complete public call. A transport `lockBus`/`unlockBus` pair
protects one SPI transaction and must use the same arbiter as every other
client of that host. The fixed lock order is instance ownership first, bus
arbiter inside the driver call.

Provide both bus callbacks or neither. Omitting them requires a dedicated
or single-owner bus. The Arduino backend supplies both to scope SPI settings
even without an external arbiter. Lock attempts receive the remaining
whole-operation budget. Zero permits only an immediate attempt.

## Transaction and deadline model

Each timed protocol operation has one modulo-2^32 millisecond deadline.
Internal configuration writes, CS setup/hold/inactive delays, sleeps, readiness
checks, and normal cleanup share that budget. After a mutation or conversion
frame may already have committed, an expired composite operation may make one
finite safety-cleanup sequence with timeout zero. That exception gives lock and
transfer callbacks no wait budget, permits only the required fixed frames and
CS timing, and permits no device sleep or retry. A manual fault cycle that still
needs its mandatory FORCE- settling time therefore remains explicitly `Fault`
until `recover(timeout)` receives a new caller-owned deadline. During
`begin()`, the optional `powerReadyDelayMs` sleep occurs before the default
protocol deadline starts.
The core cannot interrupt a blocked callback. The transport must bound its
own work. For a settling wait split across `sleepMs` and `delayUs`, the core
checks the budget again after waking. It skips the fractional delay and
reports a timeout if the remaining budget cannot cover that rounded
millisecond before the deadline.

On reads that accept timeout zero, lock and transfer callbacks receive zero
and no readiness sleep is allowed. One call can still require several
frames. For example, `readSingle(out, 0)` can read FAULT_STATUS,
consume a ready RTD frame and restore idle CONFIG after a one-shot.

`begin()` and `recover()` establish CS high and observe the inactive interval.
The core also repeats this synchronization if the CS level is uncertain.
Each successful frame follows this order.

1. Acquire the optional shared-bus arbiter.
2. Assert CS and observe setup time.
3. Transfer one contiguous frame of up to nine bytes.
4. Observe hold time and deassert CS. This edge triggers a requested one-shot.
5. Observe the CS-high inactive interval, then release any acquired lock.

A CS-control failure can put the lifecycle in `Fault` because command framing
is no longer authoritative. Callbacks map framework errors to
`MAX31865Error`. The driver preserves documented role-specific results and
health-neutral, action-free `InvalidState`, while normalizing any other
callback error to the appropriate bus-lock, chip-select, transfer, or GPIO
failure. A required deassertion after CS may already be active is the contextual
exception: rejecting that safety action with `InvalidState` cannot prove CS
high, so the driver reports and counts `ChipSelectFailed` while retaining the
original code in `detail`. The rejected callback itself is still treated as
action-free; the fault comes from the pre-existing framing uncertainty.

## Desired and observed state

The driver retains the desired persistent configuration. To apply a change,
it validates the candidate before I/O, disables conversion and bias, writes
the thresholds and sets idle CONFIG. It reads back CONFIG and the thresholds
and compares their defined persistent bits. Only a verified configuration
replaces the previous desired settings. If a partial write may have taken
effect or verification fails, `health().configurationKnown` becomes false
and the lifecycle enters `Fault`.

If every desired byte is zero, the comparison cannot tell the chip from a
silent bus. Only then the driver first writes AAh to the low threshold LSB
and reads it back, while conversion and bias are off. A wrong answer gives
`RegisterVerifyFailed`. This adds two frames to such a call.

MAX31865 lacks an ID register, RESET pin, and software-reset command. `probe()`
checks register consistency without writing and preserves counters and
`lastOperationStatus()`. A mismatch or loss of CS control can still put the
driver in `Fault`, making passive health `OFFLINE`. A successful probe alone
cannot exit `Fault`. Explicit `recover()` resolves pending commands, reapplies
and verifies the desired settings, requests a latch clear and leaves
acquisition stopped. A persistent voltage fault can immediately reassert
D2 (Rev. 3, p. 14). Use `readFaultStatus()` to check the latch afterward.

For an armed one-shot with a confirmed trigger and wired DRDY, `recover()`
reads CONFIG and all four threshold bytes before waiting. Only a match
with the power-on image prompts a second complete read. Both reads share
the recovery deadline and leave DRDY untouched. The driver skips the wait
only if both reads show CONFIG 00h, high threshold FFFFh and low threshold
0000h. It ignores only D0 of each threshold LSB (MAX31865 19-6478 Rev. 3,
Tables 1 and 2, p. 13, and Table 6, p. 16).

The driver keeps VBIAS on while armed, so a live conversion cannot have
CONFIG 00h. A reset before the trigger can leave a live conversion with
power-on thresholds. The high threshold rules out a stuck-low SPI response.
The second read guards against one corrupt CONFIG response. Two consecutive
corrupt responses that both show the complete power-on image would still
be accepted.

After both matches, recovery disarms the lost conversion without publishing
a sample. If restoration then fails, the driver enters `Fault` with
configuration unknown. It never rearms the lost conversion.

## Sampling freshness

Reading either RTD register acknowledges DRDY. Start paths flush the old
result before arming acquisition. With DRDY wired, only a low pin proves
readiness. If it stays high through the maximum conversion time, a bounded
FAULT_STATUS read checks for a latched D2 voltage fault. After one more
conversion time without D2 the wait ends with `DrdyTimeout`.

Without DRDY the driver tracks two times in the same modulo-32-bit clock.

| Notch | First deadline from start | Nominal cadence thereafter | Guard after a continuous RTD read |
| --- | --- | --- | --- |
| 60 Hz | 56 ms | 18 ms | 19 ms |
| 50 Hz | 67 ms | 21 ms | 22 ms |

The first deadline and post-read guard include one step of the clock. The
table shows a 1 ms clock. With `clockResolutionMs` of 10 the first deadlines
are 70/80 ms and the guards 30/40 ms.
Each nominal deadline marks a pending result. Further deadlines while a
result is pending add to the saturating `overrunCount` estimate. A late
read can consume a result just before its nominal deadline. To prevent a
duplicate, the driver requires both a pending result and an expired guard
before fresh acquisition. The guard can expire between nominal deadlines.
For example, after a 60 Hz read at 100 ms, the result pending at 110 ms
becomes eligible at 119 ms. The nominal cadence still advances to 128 ms.

An acknowledged RTD read starts the guard even if it was immediate,
faulted or too late to publish. A readiness check alone never consumes a
result. On first observing D2, the driver counts nominal periods through
the status read and freezes the overrun estimate. The actual halt may
have begun earlier. ADC updates can resume while D2 stays latched.
If the driver then observes D2 clear, even through `readFaultStatus()`,
it starts a full 56/67 ms wait. Later clear readings leave that deadline
unchanged. To explicitly clear the latch, stop acquisition first.
`tick()` only advances local bookkeeping. Service elapsed timing at least
once per signed half-range (intervals below 2^31 ms). Conservative waits
can skip conversions. Applications own buffering and DRDY edge capture.

## Status, output, and health boundaries

The core assembles outputs in fixed local storage. A failed operation can
still report diagnostic evidence. For example, `probe()` returns the observed
image on `ProbeMismatch`. A faulted sample can carry raw frame and decoded
fault fields on `DeviceFault` with the data-valid flag clear.

Each tracked operation updates `lastOperationStatus()` and records a single
success or failure. The failure streak is about the connection to the chip: a
bus lock error does not touch it and `DeviceFault` clears it. Lifecycle,
argument, and timeout validation occurs before the protocol operation is
created; a rejected precondition invokes no transport callback and ordinary
`NoData` likewise does not count as a transport failure. `lastOkMs` and
`lastErrorMs` use the one operation-start timestamp captured before the first
protocol callback, not a second completion-time clock read. Health counters
and timestamps are saturating or explicitly validity-qualified. `health()`, `state()`, and `end()` invoke no callbacks.

## Firmware boundary

A firmware acquisition owner should publish an application-local fixed-size
DTO, not a `MAX31865` object or a borrowed transport. It accepts engineering
data only after `status.ok()` and `MAX31865_SAMPLE_FLAG_DATA_VALID`; otherwise
it maps the explicit status and passive health to its own event policy.
Filtering, calibration persistence, stale-data acceptance, alarms, motion
interlocks, and actuator control remain outside this sensor library.

The compiled firmware-owner fixture in `test/firmware_owner_fixture.cpp`
demonstrates that boundary without becoming library code. It takes the
application instance mutex around each whole public call, then lets the driver
take the transport bus arbiter. It clamps each driver timeout to an outer request
deadline, rejects requests that cannot cover the driver's stored
`poll()` budget, and performs publication suppression if the outer deadline
expires after a successful driver return. Driver errors do not retry or recover
implicitly; recovery requires explicit recovery authorization from the
application. Dedicated-host and shared-host paths are exercised separately.
