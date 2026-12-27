# Prompt 01 — Fix continuous sample freshness without DRDY

Implement and verify [functional finding 1](../functional-audit-2026-12-25.md)
in one pass, including regression tests, documentation, independent review
and delivery. Use [the audit dispositions](../README.md#audit-findings) at
`5000f49` as evidence. Work on the current checkout. Revalidate the finding
if the code has moved. If it is already fixed, prove that with the cases
below and fill only remaining coverage or documentation gaps.

A successful fresh read must never publish an already consumed continuous
result again. Equal ADC codes from distinct conversions are valid. Keep
the immediate-read API, wired DRDY and one-shot behavior intact.

## Start and delegate

1. Read the full [AGENTS.md](../../AGENTS.md), applicable nested instructions,
   [CI workflow](../../.github/workflows/ci.yml), [repository contract](../repository-contract.md)
   and [testing guide](../TESTING.md). Fetch before editing. Record the branch,
   upstream, starting SHA, divergence and existing changes. Fast-forward only
   when safe. Keep all work on that branch and in that worktree. Preserve
   unrelated work, including untracked files. Never stash or overwrite it.
2. **Spawn two subagents before changing the driver.** Give both the audit,
   this prompt and repository instructions. Only the lead may mutate Git.
   Assign exclusive file ownership and coordinate runs that share `.pio`.
   - **Test author** owns `test/conversion_readiness_tests.cpp` and
     `test/diagnostic_cli_tests.cpp`. Add and register the cases below. Run
     the two primary traces against the unchanged driver first and report
     exact failures. Keep the device model and its timings independent.
   - **State reviewer** works read-only. Trace startup, time advancement,
     all RTD consumption exits, voltage faults, cleanup and recovery. Report
     risks and a minimal design with file and symbol references. Independently
     check the CLI attempt bound and the data-sheet assumptions.
3. **Lead** owns production code, integration, documentation, checks and
   delivery. Reproduce the baseline failure yourself before implementing.
   Review the subagents' evidence and resolve disagreements against the
   actual contract. If a delegation tool is unavailable, perform the same
   passes separately and disclose the limitation.

## Implement one shared readiness rule

Inspect `include/MAX31865/{MAX31865,CommandTable,Status,Transport}.h` and
`src/MAX31865.cpp`. Follow `startContinuousInternal`, `updateTimedReadiness`,
`tick`, `dataReadyInternal`, `waitForReadyInternal` and `readSampleInternal`
(including `consumeConversion`). A late read can consume a result that the
next nominal deadline counts again. Clearing `_readyLatched` alone leaves
`_nextReadyMs` on that schedule.

Use existing timing helpers and `kDeadlineClockQuantizationGuardMs`.
[Rev. 3, pp. 3–4, Note 5](../DATASHEET_AUDIT.md#conversion-and-settling-audit)
gives the first and later conversion limits. The following conservative
software policy applies only to continuous acquisition without DRDY.

| Notch | First eligible from start | Nominal later period | Earliest fresh read after consumption |
| --- | --- | --- | --- |
| 60 Hz | 55 + 1 = 56 ms | 18 ms, rounded from 17.6 | 18 + 1 = 19 ms later |
| 50 Hz | 66 + 1 = 67 ms | 21 ms | 21 + 1 = 22 ms later |

- Track the earliest safe fresh read separately from nominal cadence.
  A pending result needs both the original first horizon and any applicable
  post-read delay satisfied. Use a clock observation after the RTD access,
  never the poll entry time. An early immediate read must not shorten the
  initial wait. Once the delay expires, allow a pending result immediately,
  subject to the existing fault check. Do not wait for another nominal edge.
- Keep fixed-phase elapsed accounting for `overrunCount`. Advance in O(1)
  with saturating arithmetic, including missed periods between calls.
  Repeated checks at the same time must not add overruns or postpone
  eligibility. Use modulo-32-bit time comparisons. Retire expired guards
  so a serviced, unread result stays eligible across later half-ranges.
  Keep `tick(nowMs)` free of all callbacks, including clocks.
- Apply the rule at the common consumption point for `poll()`, both waiting
  and zero-wait `readSingle()`, and immediate `readSample()`. Account for a
  committed RTD read even when the operation later times out, returns a
  fault frame, fails a fault-detail read or rejects the decoded value.
  Readiness queries and failures before the RTD access must not consume
  the result. Preserve the existing `Fault` path for ambiguous transfers
  and lost CS authority. Never deduplicate by raw value or temperature.
- Preserve the latched FAULT_STATUS D2 check. Freeze elapsed overruns during
  an observed voltage halt. Check that clearing a readiness latch on a
  faulted read cannot mask the existing fault/recovery path. After an
  observed D2 clear, require the full guarded first horizon. Do not add
  automatic fault clearing or recovery.
- Audit initialization, stop/restart, `end()`, one-shot transitions, fault
  cleanup and `recover()` for any new private state. Restore it on a proven
  unchanged recovery failure. Successful recovery returns to disarmed
  `Ready`. Keep one finite operation budget, transactional outputs, SPI
  ownership, status and health tracking. No new public API, transport
  dependency, allocation, background work, hidden retry or mandatory DRDY.

## Prove the behavior

Use `DriverFixture(false)` from `test/support/DriverFixture.h`. Select
`config.initialDeviceConfig.filter` before `begin()`. Queue 8000, 8100,
8200 with `scripted.device().enqueueSample()`. Start with
`driver.startContinuous(100U)`. Drive the scripted clock to **absolute
elapsed milliseconds from the return of start**, accounting for callback
time. Use a fresh fixture per trace. Register cases in the existing test
arrays and run `python tools/run_native_conversion_tests.py`.

| Filter | First poll | Duplicate on baseline | Last guarded millisecond | Next fresh poll |
| --- | --- | --- | --- | --- |
| 60 Hz | 73 | 74 | 91 | 92 |
| 50 Hz | 87 | 88 | 108 | 109 |
| Expected after fix | 8100, counter 1 | `NoData` | `NoData` | 8200, counter 2 |
| Model conversion count | 2 | 2 | 3 | 3 |

On the original driver the first two polls both publish 8100, counters 1
and 2, while `conversionCount()` stays 2. At 91/108 the model already has
the next result. The conservative delay intentionally trades some throughput
for freshness. Assert the following with public outputs and model events.

1. Repeat with and without `tick()`. While guarded, `dataReady()` returns
   `Ok` with false. `poll()` and `readSingle(out, 0U)` return `NoData`
   without sleeping. Each such sample request increments `noDataCount`
   once. Preserve sentinel output bytes, last sample timestamp, frame,
   drop and failure counters. No extra RTD acknowledgement. Verify the
   next successful `sampleCounter`. Exercise a finite `readSingle()` with
   enough budget and a too-short budget under the existing timeout rules.
2. Replace the first poll with `readSample()`. Also read immediately at
   55/66 ms and reject a fresh poll at 56/67. Cover a read well before
   the first conversion. With wired DRDY the second poll still returns
   `NoData`, but a new pin assertion may be consumed before the elapsed
   guard. Queue equal successive codes and prove both are delivered when
   the model's conversion count advances. Retain one-shot tests.
3. Reconcile `lateElapsedReadPreservesContinuousCadence` and
   `immediateContinuousReadDoesNotRelatchConsumedElapsedSample`. At 60 Hz
   queue a fourth code 8300. Consume at 100 ms, retain two overruns, reject
   at 110 and 118, accept 8300 at 119. With no intervening consumption,
   `continuousTickAccountsForAllElapsedOverruns` must still count three
   overruns by 110. Preserve the existing checks for zero I/O.
4. Force a late committed read. At 60 Hz and 72 ms, reset the log and inject
   `makeTimedSuccess(EventKind::Transfer, 2U, 1000U)` via `addFailure`
   for `poll(out, 1U)`. Confirm transfer 1 reads FAULT_STATUS and transfer 2
   reads RTD. Require `OperationTimeout`, an RTD acknowledgement, one
   dropped frame, unchanged output, released bus and CS, and continued
   conversion. Require `NoData` at 74 and 91 ms, then 8200 with counter 1
   at 92 ms. The 91 ms check distinguishes a guard starting at poll entry
   (72 ms) from one starting after the transfer (73 ms). This tests
   consumption without publication. Also inject a failure before RTD
   access and show the pending result can still be read.
5. Exercise a guard spanning `UINT32_MAX`, repeated half-range-safe service
   with a pending result, D2 halt/clear, stop/restart and recovery rollback.
   Removing the voltage fault with `setFaultInputs(0U)` leaves D2 latched.
   To simulate observing a clear, use the existing FAULT_STATUS register
   read override. Keep the public fault-clear preconditions intact. Retain
   SPI-backed health and deadline tests. Check a consumed fault frame
   cannot be republished as a new frame.
6. Extend the single-sample CLI test with `CliFixture(false)` and
   `stream 3 1 confirm`. At 60 Hz queue three valid codes. Service once
   at time zero, then every millisecond. Verify `attempt_limit=95`
   (57 + 2 × 19), `successes=3`, `reason=complete` and cleanup to `Ready`.
   Verify `streamAttemptLimit()` in `examples/06_diagnostic_cli/Max31865Cli.cpp`.
   The existing extra attempt per later sample covers the guard in this
   trace. Keep the machine format and finite limit.

## Document, challenge and deliver

- Update public Doxygen, `README.md`, `docs/api-overview.md`,
  `docs/ARCHITECTURE.md`, `docs/KNOWN_LIMITATIONS.md` and
  `CHANGELOG.md` under `[Unreleased]`. Explain the two timing rules,
  estimated overruns, immediate reads and the throughput trade-off.
  Update the sampling guidance in `examples/02_continuous_sampling/src/main.cpp`
  and check `docs/CLI.md` for consistency. Update current status
  in the audit, `docs/README.md` and `docs/DATASHEET_AUDIT.md` after proof.
  Preserve dated observations. Leave R1 archived and R2 open. No changes
  to RTD math, the packaged file list, dependencies, workflow triggers or version.
  No release, tag, publication or claim of physical validation.
- **Self-audit the complete diff.** Trace every write to timing state and
  every exit after a committed RTD access. Try to disprove freshness by
  varying late-read offsets across a full period at both filters. Check for
  both duplicates and permanent suppression. Include equal-code controls.
  **Spawn a fresh read-only reviewer** who authored no changes to inspect
  the diff, test registration, omitted paths, timing math and evidence.
  Resolve each finding with a test or a documented reason. Rerun affected
  checks after fixes. Do not relax assertions, gates or the device model.
- Run the focused commands below as the relevant code changes. Then run
  the static commands from CI, `python tools/run_native_suite.py`,
  `doxygen Doxyfile`, `python tools/check_packaged_consumer.py` and
  `git diff --check`. Use the [testing commands](../TESTING.md) for both
  sanitizers where supported and all 12 Arduino builds. On Windows use
  only `.\scripts\pio.cmd` for PlatformIO. If it cannot find the managed
  installation, stop and report it. Never install another Core.

  ```powershell
  python tools/run_native_conversion_tests.py
  python tools/run_native_spi_api_fuzz_tests.py
  python tools/run_native_transport_tests.py
  python tools/run_native_fault_tests.py
  python tools/run_native_cli_tests.py
  ```

- Follow AGENTS for each completed chunk. Stage only owned hunks, check
  the staged diff, commit and push without force. Verify upstream sync.
  Treat the sampling change as significant behavior. Check the existing
  CI run for the **exact final SHA** through terminal results. Dispatch
  only if needed. Fix confirmed failures and verify the resulting revision.
- Report the before/after traces, changed files, self-audit and reviewer
  dispositions, commits, sync and exact CI result. Distinguish passed,
  failed, blocked and unrun checks. Separate host tests, target builds,
  installed consumers and HIL. State any remaining limitations.
