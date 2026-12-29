# Prompt 01 — Verify and complete the MAX31865 audit corrections

Run this as **one implementation task** in the MAX31865 repository. Verify
each finding on the current checkout, correct every remaining demonstrated
gap, test the result, audit your own work and deliver it. Do not stop at a
plan. If all corrections are present, report the evidence and leave the
tree unchanged.

Start with both tables in [the audit index](../README.md#audit-findings).
At `87866cb` the only confirmed driver defect had been fixed in `355ef50`
with a voltage-fault follow-up in `ba90938`. The source notes and public
contracts were corrected in `16606f3`, the audit records in `7cf4ba5` and
the documentation links in `87866cb`. Treat these as comparison points.
Check current behavior before applying any historical change.

## Start and delegate

1. Read [AGENTS.md](../../AGENTS.md), applicable nested instructions,
   [CI](../../.github/workflows/ci.yml), the [repository contract](../repository-contract.md)
   and [testing guide](../TESTING.md). Before edits, run `git fetch origin`,
   `git status -sb`, `git branch -vv` and
   `git rev-list --left-right --count 'HEAD...@{upstream}'`. Record the
   existing changes. Fast-forward only when safe. Record the starting SHA
   after synchronization. Stay on the current branch and worktree.
   Preserve unrelated edits and untracked files.
   Never stash, discard or commit someone else's work.
2. **Spawn three read-only subagents before editing.** Give each this prompt,
   the repository instructions and the same starting SHA. Restrict each
   worker to its assigned review with no further delegation. Ask for a verdict,
   file and symbol or page reference, counterevidence and minimal correction
   for each assigned item. Wait for their findings before changing those files.
   - **Driver reviewer** checks F1–F3 against the driver, model, registered
     tests and CLI. Check guard handling on paths that consume without publishing.
   - **Source reviewer** checks S1–S8 against the original tables, diagrams,
     public headers, guides and curated notes. Verify each disputed value.
   - **Integration reviewer** checks P1, R1 and R2 against Git history, the
     shipped component, SDK evidence and hardware acceptance rules.
3. **You own integration, edits, test runs and all Git mutations.** Independently
   check the evidence, resolve disagreements and keep a checklist with one
   entry per finding, including each subrow referenced below. Use `corrected`,
   `already correct`, `rejected`, `qualified` or `open` and record the reason.
   If a worker slot is busy, sequence the reviews. If delegation is unavailable,
   perform separate passes yourself and disclose the limitation.

## F1–F3 · Verify the functional finding

Read the [functional audit](../functional-audit-2026-12-25.md). Follow
`scheduleFirstResult`, `updateTimedReadiness`, `updateTimedHalt`,
`dataReadyInternal`, `readFaultStatusInternal` and `readSampleInternal`
through `consumeConversion` in `src/MAX31865.cpp`. Inspect the cases and
their registration in [conversion tests](../../test/conversion_readiness_tests.cpp).
Keep [the device model](../../test/support/Max31865DeviceModel.cpp) independent.

**F1. Fresh continuous reads without DRDY.** Reuse `lateReadTrace` and
`latePollCannotRepublishConversion`. For each row use a fresh
`ContinuousFixture(false)`. Its `start(filter)` sets the filter before
`begin()`, queues 8000, 8100 and 8200 and calls `startContinuous(100U)`.
Use `advanceTo` for **absolute** offsets from its return. Check each poll's
status, published `sampleCounter` and the model's `conversionCount()`.

| Filter | First eligible / nominal period / guard after read | Poll times (ms) | Expected results |
| --- | --- | --- | --- |
| 60 Hz | 56 / 18 / 19 ms | 73, 74, 91, 92 | 8100, `NoData`, `NoData`, 8200 |
| 50 Hz | 67 / 21 / 22 ms | 87, 88, 108, 109 | 8100, `NoData`, `NoData`, 8200 |

Both rows must show model counts 2, 2, 3, 3 and published counters 1, 2.
On `c3bb6b0` the second poll published conversion 2 again. Compare to the
recorded baseline without resetting the checkout. Keep the nominal overrun
schedule separate from the extra millisecond of clock guard. At 60 Hz a
read at 100 ms leaves the 110 ms deadline intact but blocks fresh publication
through 118 ms. The pending result becomes eligible at 119 ms.

**F2. Test the alternatives individually.** Verify every row of “Which
observations count as duplicates?” in the audit. Wired DRDY must reject
the second poll and can deliver conversion 3 at 91/108 ms. Equal codes
from distinct conversions are valid. `readSample()` is immediate. Its
acknowledgement still guards the next fresh read without DRDY. Verify
`tick()` performs zero I/O. Use `checkGuarded()` to check `dataReady()`,
`poll()` and `readSingle(out, 0U)`. Preserve output and failure streaks on
`NoData`. Check acknowledged faults, drops and committed timeouts. A
committed timeout starts the guard without publishing. A failure before
transfer consumes nothing. An attempted RTD transfer with unknown completion
must disarm acquisition and enter `Fault` pending explicit recovery.
Check wrap, stop/restart, recovery rollback, counters and unchanged one-shot
behavior. Verify `stream 3 1 confirm` in `test/diagnostic_cli_tests.cpp`
at 60 Hz without DRDY gives `attempt_limit=95`, three successes and `Ready`.
The historical 624-trace sweep was separate from the registered suite.
Only claim a new sweep if you run and record it.

**F3. Voltage faults.** In continuous mode without DRDY, preserve nominal
overruns through the first D2 observation, including bus wait, then freeze
the estimate. Check explicit status, readiness and consumed fault frames.
For a separate model control, assert the voltage fault at 10 ms and first
call `readFaultStatus()` at 100 ms. Expect zero model
conversions and estimates of 2 at 60 Hz or 1 at 50 Hz. The count cannot
date the physical halt. Removing the input fault permits ADC updates while
D2 stays latched. Use the existing FAULT_STATUS read override to simulate
observing clear. Restart the full 56/67 ms wait once, even if the status
API sees clear first. Check that `clearFaults()` returns `Busy` during
conversion and is available in `Ready` after a successful stop.

## S1–S8 · Verify sources and correct affected claims

Use the [data-sheet audit](../DATASHEET_AUDIT.md), [source inventory](../extracted-md/00_document_inventory.md)
and [local Rev. 3 PDF](../source-pdfs/datasheets/max31865_datasheet_rev3_2015-07.pdf).
Check the official edition and amendments before changing a claim. Read the
rendered columns and figures. Cite pages, tables or clauses in corrected
notes. Preserve originals, raw extractions and vendor files. Keep restricted
sources and private links out of Git. Record unavailable inputs and continue.

- **S1.** Check all five corrections in the
  [electrical tables](../extracted-md/03_electrical_and_timing.md)
  separately against pp. 2–4, Note 3. TYP includes RTDIN leakage of
  2/5/14 nA for the three on-state temperature ranges, bias load regulation
  30 mV/mA, ADC full-scale input equal to the reference differential,
  full-scale error and INL each ±1 LSB, and DRDY high delay 50 ns. Do not
  promise these as limits.
- **S2.** Check Tables 1–7 against `CommandTable.h` and
  `src/MAX31865_Protocol.cpp`. Verify addresses 00h–07h, POR, CONFIG fields,
  command isolation, 15-bit packing and ignored threshold D0. Decode D7/D6
  high/low thresholds, D5 REFIN− high, D4 REFIN− low, D3 RTDIN− low and D2
  voltage fault. D5–D3 compare to 85% VBIAS, D4/D3 with FORCE− open.
- **S3.** Check pp. 3–4, 8, 13 and 16–19. Require MSB-first SPI mode 1 or 3,
  ≤5 MHz, manual CS and setup/hold/inactive minima of 400/100/400 ns. The core
  requests 1 µs each. CS rising triggers one-shot and is the automatic
  fault-cycle timing reference. Avoid a universal command-commit claim.
  Either RTD byte can acknowledge DRDY from address decode before CS rises
  (Figure 9).
- **S4.** Check pp. 3–4, 12–14 and 19. First/one-shot maxima are 55/66 ms and
  subsequent maxima 17.6/21 ms at 60/50 Hz. Bias settling of 10.5 RC + 1 ms
  satisfies 5 RC + 1 ms. Above 100 µs RC the sheet recommends manual timing
  and the driver rejects automatic detection before I/O. Only automatic
  detection has a 600 µs maximum. Verify clear, manual step 1, 200 µs + 5 RC,
  step 2, 200 µs, D3:D2 completion check and cleanup under one deadline. Both
  waits follow Figure 4.
- **S5.** Check pp. 2, 10, 15 and 19. Use code/32768, shift once and allow the
  exact 32767 full-scale code. RREF is 350–10000 Ω. Preserve the Rev. 3
  default C = −4.18301e−12. IEC 60751:2022 ed. 3 clause 4.2 gives −4.183e−12.
  At −200 °C, PT100, 400 Ω RREF the difference is 0.0000024 Ω or 0.000196608
  code. Preserve custom curves and domains.
- **S6.** Verify `probe()` is read-only and preserves counters and
  last-operation status. Mismatch or lost CS control can still cause `Fault`.
  Settings skip RTD bytes. Raw access and dumps require `Ready`.
  Check `dumpRegisters()` returns `Busy` during managed acquisition.
  `registerReadbackTest()` writes the low threshold LSB and attempts
  restoration and verification. Raw CONFIG rejects auto and transient
  commands. `restoreWritableDefaults()` restores defined fields and requests a
  clear. FFFEh matches the defined FFFFh threshold bits. No reset is implied.
  Persistent D2 can reassert.
- **S7.** Check both equality cases in `thresholdsFaultLatchAndClearCommand`
  in `test/device_model_tests.cpp`. Preserve the inclusive model. Pages 11 and
  16 include equality, p. 21 includes high equality, Figure 4 and Tables 10–12
  use strict comparisons. Keep silicon behavior open. For an open RTDIN+ in
  3-/4-wire circuits, describe the p. 21 suggestion of 10 MΩ to BIAS and the
  need for board validation.
- **S8.** Review all eight discrepancies and 22 limits by row name in the
  [source comparison](../extracted-md/08_variant_differences_and_open_questions.md).
  Confirm SSOP pin 19 is GND1 tied to GND2. Use the fitted RTD curve despite
  conflicting alpha values in Design Solution 67. Separate the −200 to +850 °C
  RTD domain from −40 to +125 °C converter ambient. Keep IO-Link index 261
  specific to MAXREFDES42. Preserve Note 8's printed 10 ms and the separate
  200 ns SCLK edge limit. Do not infer features or defects from silence.

Check consistency across `include/MAX31865/{MAX31865,Transport}.h`,
`docs/extracted-md/`, the audit index, API overview, architecture, Arduino,
ESP-IDF, bringup, limitations and testing guides. Preserve dated observations
and distinguish them from new results. Edit only affected passages.

## P1, R1 and R2 · Respect the integration decisions

- **P1.** Compare [the retained branch](../RETAINED_BRANCH_AUDIT.md) using
  the comparison commands there after fetching. Check each commit
  against main. `d0c2ba1` ignores the timeout and GPIO setup result, uses
  automatic CS and conflates DRDY status with level. `57c8db7` checks an
  absent example. The current interfaces supersede `7b4bcf8`. Compare the
  `5263d90` wrapper blob with main.
  Record drift separately. Leave the branch intact. No cherry-picks.
- **R1.** Keep the [later proposal](../archive/native-esp-idf/README.md)
  archived. Check the [pinned SDK call path](../ESP_IDF.md#esp-idf-601-polling-audit)
  including acquisition, polling start/end and queued timeouts. On 6.0.1
  S3 the `cmd.update` wait before `cmd.usr` lacks a software deadline.
  S2 skips that loop. Neither observation proves a physical stall or a
  finite end-to-end bound. If the pinned SDK is available, run the documented
  `python tools/run_idf_polling_probe.py <sdk-checkout>` and report simulated
  ordering separately. Confirm the shipped component still registers only
  the neutral core and protocol files. Reopening requires bounded return
  with transfer complete, CS safe to release and buffers reusable even on
  failure.
- **R2.** Check [the HIL matrix](../TESTING.md#required-hil-matrix) against
  any dated board evidence and explicit acceptance. Run the offline parser
  tests. Serial success leaves `hil_accepted` false. Record any missing
  boards, fixtures, fault tests, equality edges, timing captures and soak
  evidence. Leave qualification open without evidence. No flashing, live
  fault injection, release or tag in this task.

## Implement, challenge and deliver

1. For a reproducible behavior gap, capture the failing case on the untouched
   driver, add or extend a registered regression, implement the smallest
   shared fix and rerun it. If a confirmed fix lacks regression coverage,
   add it to the appropriate existing runner. For a documentation gap,
   correct the claim and cite the evidence. Keep the synchronous API,
   one finite operation budget,
   framework-neutral core, application-owned arbitration, health semantics
   and allocation-free steady state. No hidden retries, new adapter, version
   bump or edits to generated files. For changed behavior update the relevant
   Doxygen, README, guides, examples, tests and `[Unreleased]` together.
2. Run these checks from the repository root. Inspect registration and actual
   assertions before reporting coverage. Use the existing native suite to
   run the conversion, fault, device model, protocol, transport, API and CLI
   tests. Avoid running overlapping builds in the same output directory.

   ```powershell
   python tools/check_deleted_api.py
   python tools/check_core_timing_guard.py
   python tools/check_transport_contract.py
   python tools/check_framework_boundaries.py
   python tools/check_firmware_integration_contract.py
   python tools/test_run_max31865_hil_parser.py
   python tools/run_native_suite.py
   git diff --check
   ```

   For changed Doxygen inputs run `doxygen Doxyfile` and verify links in
   generated pages. For driver or package changes also run all CI static
   checks, both sanitizer variants where supported, the packaged consumer
   check and all 12 pinned S2/S3 example builds per [TESTING.md](../TESTING.md).
   On Windows use only `.\scripts\pio.cmd` for PlatformIO. If it cannot find
   the managed Core, stop and report it. Never install another Core.
3. **Audit your own work.** Review the full diff against your starting SHA
   and compare the final tree to every checklist entry. Trace early exits
   after RTD acknowledgement, verify no permanent suppression of fresh data
   and try to disprove each changed claim. Verify historical citations,
   test registration and consistency of headers, source notes and guides.
   **Spawn a fresh read-only reviewer** who authored no changes to challenge
   the diff and remaining dispositions, even for a no-change outcome.
   Resolve each objection with evidence, fix confirmed issues and rerun
   affected checks. Never weaken assertions, change the model to match the
   driver or bypass a gate.
4. For each completed change, stage only owned hunks, inspect `git diff --cached`
   and `git diff --cached --check`, commit and push on the existing branch.
   Confirm synchronization after fetching. Never force-push. Follow AGENTS
   for major changes and verify CI through completion on the exact final
   SHA. Dispatch only if needed. Fix failures at their cause and reverify.
   Small documentation-only changes need focused local checks. If nothing
   changed, skip commits, pushes and CI dispatch.
5. Return a concise disposition table with evidence for each finding.
   Group unchanged source rows by link and count only after checking each
   one. List exceptions individually. Include the two timing traces,
   reviewer objections and resolutions, changed files, commits, sync,
   checks passed, failed, blocked or skipped and remaining hardware evidence.
   Separate native results, target builds, package checks and board runs.
