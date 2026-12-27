# MAX31865 functional bug audit

Original review on 2026-12-25 at [c3bb6b0](https://github.com/janhavelka/MAX31865/commit/c3bb6b0bae6fa0ffa3ca28c830465bdee6638024).
Rechecked on 2026-12-27 at [153c3d7](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/docs/functional-audit-2026-12-25.md).
The driver and test model are identical at both revisions.

## 1. Continuous polling without DRDY can publish a conversion twice

**Keep · Medium severity · Open.** A successful `poll()` promises a fresh
conversion. A late read followed closely by another poll can count one
conversion as two valid samples. This can bias an average or advance a
sample-count decision early. The failure requires continuous acquisition
using elapsed time for readiness. The host tests establish neither the
frequency of occurrence on a board nor a fault in one-shot acquisition.

### Reproduction and controls

Use a fresh `DriverFixture(hasDrdy)` for each row. Set
`config.initialDeviceConfig.filter` before `begin()`. Queue codes 8000, 8100
and 8200 with `scripted.device().enqueueSample()`, then call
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

### Why the second poll succeeds

1. [Start](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/src/MAX31865.cpp#L2742-L2752)
   sets the first deadline to 56 ms at 60 Hz, including a 1 ms clock guard.
2. At 73 ms the model already holds conversion 2.
   [Timed readiness](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/src/MAX31865.cpp#L1821-L1843)
   advances the deadline from 56 to 74 ms on the original schedule.
3. [Consumption](https://github.com/janhavelka/MAX31865/blob/153c3d71f7bb33aa3260604e4a50303d6ff4e019/src/MAX31865.cpp#L3354-L3375)
   clears the latch but leaves that deadline in place without DRDY. At
   74 ms the latch sets again. A clear voltage-fault bit cannot establish
   that conversion 3 has completed.

The [public contract](../include/MAX31865/MAX31865.h) distinguishes fresh
acquisition from immediate `readSample()`. Two variants reproduce the same
defect.

- Calling `tick()` before the polls still lets `dataReady()` report true
  at the second time. Replacing the second poll with `readSingle(out, 0U)`
  also publishes the duplicate in continuous mode.
- Replacing the first poll with `readSample()` reproduces the duplicate.
  The incorrect result is the **subsequent fresh poll**. The immediate
  read itself makes no freshness promise.

**Exclude the timeout case from the duplicate count.** A completed RTD
transfer that crosses its deadline can acknowledge a result without
publishing it. A later successful read of that result alone does not
demonstrate two publications.

### What a fix must preserve

Keep the estimate of elapsed periods and overruns separate from the test
for a new result. One conservative option is to require a full maximum
period plus a clock guard after each consuming RTD access, while retaining
the initial conversion deadline. This can skip a legitimate early result.
Account for immediate reads and acknowledged transfers that timed out.

Turn the two elapsed-only rows into regressions. Require `NoData` on the
second poll with unchanged output and sample counter, then 8200 with counter
2 on the third. Keep the wired and equal-code controls. Reconcile
`lateElapsedReadPreservesContinuousCadence` and
`immediateContinuousReadDoesNotRelatchConsumedElapsedSample` in the
[existing tests](../test/conversion_readiness_tests.cpp). Both expect
readiness at 110 ms after a 100 ms read. Neither exercises the one-millisecond
gap above.

The original audit also inspected stop, fault clearing and detection,
register access and RTD math statically. It reported no further findings
in those paths. All 12 runners in `python tools/run_native_suite.py` passed
on recheck. The timing cases above ran in a separate C++17 probe with the
unmodified driver and device model. No physical measurements were taken.
