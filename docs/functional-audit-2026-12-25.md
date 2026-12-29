# MAX31865 functional bug audit

Original review on 2026-12-25 at [c3bb6b0](https://github.com/janhavelka/MAX31865/commit/c3bb6b0bae6fa0ffa3ca28c830465bdee6638024).
Rechecked on 2026-12-27 at [153c3d7](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/docs/functional-audit-2026-12-25.md).
The driver and test model are identical at both revisions.

## 1. Duplicate continuous samples without DRDY

**Confirmed on the baseline, fixed in `355ef50`, unreleased.** The
2026-12-29 review replayed the traces on `c3bb6b0` and `e6549f4`. The
driver and model at `3086662`, the last revision before the fix, also
match the baseline. Medium severity applies to the old elapsed-time
path. It could bias a running average or complete a sample count early.
The host results do not establish how often this would occur on a board.

### Results on `e6549f4`

| Filter without DRDY | Elapsed ms | Corrected result | Model conversions |
| --- | --- | --- | --- |
| 60 Hz | 73, 74, 91, 92 | 8100, `NoData`, `NoData`, 8200 | 2, 2, 3, 3 |
| 50 Hz | 87, 88, 108, 109 | 8100, `NoData`, `NoData`, 8200 | 2, 2, 3, 3 |

Both traces publish counters 1 and 2. At 91/108 ms the model already has
conversion 3, but the guarded interval has one millisecond left. The
[registered tests at `e6549f4`](https://github.com/janhavelka/MAX31865/blob/e6549f4ee3bc227d24c0282388aba619860da4f3/test/conversion_readiness_tests.cpp) passed all
40 cases. The fix separates the nominal schedule in `updateTimedReadiness()`
from the guard set by `readSampleInternal()`. The guard can skip early
conversions. With wired DRDY the same model can deliver conversion 3
at 91/108 ms.

A separate host sweep at `e6549f4` passed 624 traces and 3,120 guarded
intervals. It covered each integer offset from the first deadline
(0–17 ms at 60 Hz and 0–20 ms at 50 Hz), with and without clock wrap,
an immediate first read, equal codes and `tick()`. Each of the 39 offsets
had 16 combinations and five intervals per combination. This was a
one-off probe outside the registered suite.

### Baseline reproduction and controls

Use the unmodified `c3bb6b0` driver and a fresh `DriverFixture(hasDrdy)`
for each row. Set `config.initialDeviceConfig.filter` before `begin()`.
Queue codes 8000, 8100 and 8200 with `scripted.device().enqueueSample()`,
then call
`driver.startContinuous(100U)`. Advance the scripted clock to each elapsed
time relative to the return from start and call `driver.poll(sample)` once.
Record `sample.rawCode` and `sample.sampleCounter` on success and the model's
`conversionCount()` on every call.

| Filter | DRDY | Elapsed ms | Raw code or status | Published counters | Device conversions |
| --- | --- | --- | --- | --- | --- |
| 60 Hz | Absent | 73, 74, 92 | 8100, 8100, 8200 | 1, 2, 3 | 2, 2, 3 |
| 60 Hz | Wired | 73, 74, 92 | 8100, `NoData`, 8200 | 1, –, 2 | 2, 2, 3 |
| 50 Hz | Absent | 87, 88, 109 | 8100, 8100, 8200 | 1, 2, 3 | 2, 2, 3 |
| 50 Hz | Wired | 87, 88, 109 | 8100, `NoData`, 8200 | 1, –, 2 | 2, 2, 3 |

The decisive observation is the unchanged conversion count on the second
successful poll. In a separate control, queueing 8100 for both the second
and third conversions and reading them a full guarded period apart produced
equal codes while the conversion count advanced from 2 to 3. Comparing raw
values would discard valid measurements.

The [model](../test/support/Max31865DeviceModel.cpp) uses 55 ms then 18 ms
at 60 Hz. The second interval rounds up the 17.6 ms maximum in
[Rev. 3, pp. 3–4, Note 5](https://www.analog.com/media/en/technical-documentation/data-sheets/MAX31865.pdf).
The 50 Hz case uses the specified 66 ms and 21 ms maxima directly. Both
cases are host reproductions. The exact poll times are test inputs.
The same window exists at the typical 60 Hz times in Rev. 3. Starting
at time zero gives completions at 52, 68.7 and 85.4 ms. Both 73 and
74 ms fall between the same two completions.
This calculation illustrates the timing window without measuring a board.

### Why the second poll succeeded on the baseline

1. [Start](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/src/MAX31865.cpp#L2742-L2752)
   sets the first deadline to 56 ms at 60 Hz, including a 1 ms clock guard.
2. At 73 ms the model already holds conversion 2.
   [Timed readiness](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/src/MAX31865.cpp#L1821-L1843)
   advances the deadline from 56 to 74 ms on the original schedule.
3. [Consumption](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/src/MAX31865.cpp#L3354-L3375)
   clears the latch but leaves that deadline in place without DRDY. At
   74 ms the latch sets again. A clear voltage-fault bit cannot establish
   that conversion 3 has completed.

### Which observations count as duplicates?

The [public contract](../include/MAX31865/MAX31865.h) promises freshness
for successful `poll()` and `readSingle()` calls. Count a duplicate when
a fresh call republishes a previously delivered device conversion.

| Observation | Disposition | Reason |
| --- | --- | --- |
| Two late polls without DRDY | Confirmed, fixed | The baseline sample counter advanced twice while the model conversion count stayed at 2. |
| `tick()` then `dataReady()` | Same cause | The old latch could report true too early. Checking readiness alone publishes nothing. |
| `readSingle(out, 0U)` as the second call | Same defect | The baseline could publish the duplicate through either fresh-read API. |
| `readSample()` then `poll()` | Same defect | Only the subsequent fresh poll violated its contract. Repeated immediate reads are allowed. |
| Wired DRDY | Excluded | The second poll returned `NoData` on both revisions in these traces. |
| Equal raw codes | Insufficient evidence | Separate conversions can measure the same resistance. Use the model conversion count. |
| A committed timeout then one successful read | Excluded | The timeout can acknowledge a frame but publishes no sample. The current driver still starts the guard. |

### Voltage-fault accounting

The [follow-up in `ba90938`](https://github.com/janhavelka/MAX31865/commit/ba909389e03244c4e26a3d3550b6f91b9e65c031)
counts nominal periods through the first **observation** of D2, including
time waiting for the bus. It cannot locate the physical start of a halt.
For example, in the `e6549f4` model, asserting the voltage fault at 10 ms
and first calling `readFaultStatus()` at 100 ms yielded zero conversions
and an `overrunCount` of 2 at 60 Hz or 1 at 50 Hz. These are estimates.

Removing the fault lets the ADC resume while D2 stays latched. In the
continuous no-DRDY tests, a register override simulates observing D2
clear. That first clear starts the full 56/67 ms wait, even when
`readFaultStatus()` sees it before a poll. Calling `clearFaults()` while
converting returns `Busy`. A successful `stop()` allows an explicit
clear in `Ready`. Starting continuous acquisition also requests a latch clear.
The [CI run for `ba90938`](https://github.com/janhavelka/MAX31865/actions/runs/52132714301)
passed all 17 jobs.

### Regression coverage

The [baseline tests](https://github.com/janhavelka/MAX31865/blob/308666279582d86a6a881050b0dca04d074ee88c/test/conversion_readiness_tests.cpp)
`lateElapsedReadPreservesContinuousCadence` and
`immediateContinuousReadDoesNotRelatchConsumedElapsedSample` expected
readiness at 110 ms after a 100 ms read. The
[revised tests](../test/conversion_readiness_tests.cpp) preserve the
overrun estimate, reject fresh reads through 118 ms and accept the pending
result at 119 ms. An immediate read or a committed transfer that times out
also starts the guard.

The original audit also inspected stop, fault clearing and detection,
register access and RTD math statically. It reported no further findings
in those paths. Before the fix, all 12 runners in
`python tools/run_native_suite.py` [passed](https://github.com/janhavelka/MAX31865/actions/runs/52125703124).
A separate C++17 probe exposed
the baseline failure using the original driver and device model.
