# Standalone diagnostic CLI

`examples/06_diagnostic_cli` is an application-owned Arduino bringup and
diagnostic tool. It owns the shared `SPI` instance, backend, driver, begin
configuration, and transport observer, then passes borrowed pointers into a
fixed-storage command engine. It creates no task, mutex, queue, dynamic command
object, or hidden recovery policy.

Build and upload `ex_diagnostic_s2` or `ex_diagnostic_s3`, connect at 115200
baud, and enter `help`. Review
`examples/06_diagnostic_cli/DiagnosticConfig.h` before flashing; its pins,
physical wire mode, notch filter, RREF, RTD R0, and input RC are example values.
Example 06 is self-contained and does not include files from `examples/common`.

## Input and safety contract

The serial shell stores at most 191 characters, consumes at most 32 received
bytes per Arduino `loop()` pass, accepts at most 12 whitespace-separated tokens,
and discards an overlong line as one error. The command parser performs its own
bounded 192-byte scan and rejects non-printable input (horizontal tab is the
only accepted control character). Parser errors still emit a correlated command
boundary. It uses fixed arrays, not Arduino `String`. `service()` advances at
most one due cooperative job step per loop.

The catalog marks commands that require the exact final token `confirm`.
These include device configuration changes, acquisition and job control,
register writes, fault cycles and counter resets. Missing or misplaced
confirmation rejects the command before the operation.

Some commands have side effects without confirmation. `format` and `timeout`
change CLI settings. Reading RTD data can acknowledge DRDY. Both `poll` and
`wait` restore idle CONFIG when they consume a one-shot. Commands use finite
driver deadlines and never retry or invoke `recover()` implicitly.

If SPI or control-pin setup fails, the CLI reports the failure and remains
available for local inspection. It skips device initialization. After
successful transport setup, the CLI attempts `begin()` once at
startup. This can write the configured image and clear latched faults before
the first command. A later `begin confirm` uses the startup settings and
current CLI timeout. Changes made with commands such as `wire` and `filter`
do not survive `end confirm` followed by `begin confirm`.

Use `stop confirm` and check its result before `end confirm` if acquisition
is active. The latter only releases local state and cannot switch off a
running converter. The example's 1000 µs RC requires `fault-manual confirm`.
Only use `fault-auto confirm` with a fitted and configured RC of at most 100 µs.

## Command catalog

| Command | Arguments | Purpose |
| --- | --- | --- |
| `help` | `[command]` | Print the complete catalog or one command contract. |
| `format` | `human\|machine` | Select interactive text/prompt or stable `REC` records. |
| `version` | | Print library/git/target/framework/build identity and the hardware-evidence disclaimer. |
| `wiring` | | Print application pins, SPI clock and limit, and startup wire mode and notch. Use `settings` for current values. |
| `timeout` | `[milliseconds]` | Print or set the bounded default used by later CLI operations. |
| `telemetry` | | Print uptime and valid/optional free-heap telemetry. |
| `state` | | Print lifecycle and cooperative-job state. |
| `health` | | Print passive health, counters, validity, and last status. |
| `counters` | `show` or `clear confirm` | Print accounting; clearing is rejected while a job is active. |
| `begin` | `confirm` | Initialize from the stored complete begin configuration. |
| `end` | `confirm` | Perform zero-I/O unbind/local reset. |
| `recover` | `[timeout_ms] confirm` | Reapply and verify the desired image. |
| `probe` | | Compare registers with the desired image. A mismatch enters Fault while preserving counters and last-operation status. |
| `settings` | | Read typed CONFIG and threshold settings. |
| `offline` | `threshold confirm` | Set the passive-health failure-streak threshold, 1..255. |
| `bias` | `on\|off confirm` | Set desired idle VBIAS. |
| `wire` | `2\|3\|4 confirm` | Set the desired lead-compensation mode. |
| `filter` | `50\|60 confirm` | Set the notch filter. |
| `rtd` | `get` or `set rref r0 tau_us min_c max_c confirm` | Read/change local scaling, RC timing, and CVD domain. |
| `cvd` | `set a b c confirm` | Replace local CVD coefficients. |
| `start` | `confirm` | Start continuous conversion after bounded settling. |
| `trigger` | `confirm` | Arm one split one-shot conversion. |
| `stop` | `confirm` | Stop conversion/job and restore desired idle VBIAS. |
| `ready` | | Check DRDY or elapsed maximum exactly once. |
| `poll` | | Consume one fresh armed result or return `NoData`. |
| `read` | | Read buffered RTD data without checking freshness. Rejected during an armed one-shot. |
| `wait` | `[timeout_ms]` | Wait for and consume an already armed result. |
| `one` | `[timeout_ms] confirm` | Run one complete bounded one-shot. |
| `stream` | `count interval_ms confirm` | Cooperative continuous job targeting 1..100000 successful samples; interval 1..60000 ms. |
| `stress` | `count confirm` | Cooperative bounded one-shot job from Ready; count 1..100000. |
| `job` | | Print job kind, progress, outcomes, and elapsed time. |
| `cancel` | `confirm` | Cancel the active job and run bounded stop cleanup. |
| `faults` | | Read and decode latched fault status. |
| `fault-clear` | `confirm` | Request a latch clear in Ready. |
| `fault-auto` | `confirm` | Run a fresh automatic cycle; rejected when RC > 100 us. |
| `fault-manual` | `confirm` | Run the fully timed two-step manual fault cycle. |
| `thresholds` | `get raw\|ohms\|c` or `set raw\|ohms\|c low high confirm` | Read or set low and high thresholds. Verify equality behavior on hardware. |
| `reg` | `read addr [length]`, `dump`, `write addr value confirm`, `verify addr value confirm`, `test confirm`, or `defaults confirm` | Validated register diagnostics. Reads and `dump` work in `Ready` and `Fault`, everything else only in `Ready`. An explicit span is bounded within 00h..07h. |
| `convert` | `code n`, `resistance ohms`, or `temperature c` | Run local status-returning conversion helpers. |

Integer input accepts the command parser's C-style base notation where
applicable, so a register address/value may be entered as decimal or `0x...`.
Floating input must be finite. Timeouts are 1..`INT32_MAX` milliseconds.

## Cooperative jobs

`stream` performs `startContinuous()` once, then each due service step calls
`poll()`. Its target counts successful samples, not polls. `NoData` is counted
separately and is not treated as a transport failure. A deterministic attempt
ceiling prevents a stuck DRDY or repeated error from leaving a finite stream
job active forever. The ceiling is
`1 + ceil((single_ms + elapsed_guard_ms) / interval_ms) + (count - 1) *
(1 + ceil(continuous_ms / interval_ms))`; reaching it before the sample target
ends the job with `reason=attempt_limit`. `elapsed_guard_ms` is 1 when DRDY is
absent (covering the millisecond clock-quantization guard) and 0 when wired
DRDY provides the completion proof. For example, with the 60 Hz notch,
no DRDY, a 1 ms interval and immediate first service, the limit for
three samples is 95. With negligible callback time, the extra attempt
per later sample covers the guard and results arrive at 56, 75 and 94 ms.
The guard starts after the read. A transfer that crosses a millisecond
boundary can therefore exhaust this tight attempt budget.

`stress` validates Ready before creating the job and runs at most one
`readOneShot()` per service step. Both jobs track attempts, successes,
failures, no-data responses, the attempt limit and the first failure status.
Completion, `cancel confirm` or `stop confirm` runs bounded cleanup whenever
the job owns continuous conversion or left the driver outside Ready
(including an armed timed-out stress one-shot).

While a job is active, the command table permits only explicitly marked
inspection/control commands. Other device/configuration commands are rejected
with guidance to use `job` or `cancel confirm`. In particular, `poll` is gated
so an operator cannot consume a stream sample outside the job accounting. The
CLI is cooperative, but the application still must choose an interval
compatible with conversion time and serial-output load.

Each job records the current `timeout` in the `operation_timeout_ms` field of
`JOB_BEGIN`. Each acquisition uses that budget. If cleanup calls `stop()`,
its budget is the larger of that value and `singleConversionTimeMs() + 2` ms.
Later `timeout` commands affect only future commands and jobs.

Stress/stream results are diagnostic observations, not proof of analog
accuracy, long-term reliability, or machine safety.

## Machine records

Every parsed nonempty command is enclosed by newline-delimited
`COMMAND_BEGIN id=... command=...` and `COMMAND_END id=...` records, in human
and machine modes. The matching end record carries terminal success, numeric
and named status, detail, and elapsed milliseconds. Parsing/confirmation/job
gate rejections also close the boundary, so a host can correlate completion
without waiting for a prompt.

`format machine` disables the prompt and selects `REC` records immediately.
`format human` switches back before reporting its own result. In machine
mode, match the single `REC result` for a command by its `id`. That record
includes the operation, numeric and named status, and `detail`. Commands
that only print cached data also emit a result.

A job uses its originating command ID for later failures. During `cancel`
or `stop`, a `job_first_failure` or `job_cleanup` result can appear inside
the new command boundary with the original ID. Keep these records separate
from the result of the command that ended the job.

Use `command_id` on `JOB_BEGIN` and `JOB_END` to correlate a job with the
command that started it. Job-step results use that command's `id`. Payloads
such as `REC sample` and `REC job_end` do not carry their own command ID.
Associate them with the active job and use `job` to query progress.
Hosts must treat unknown fields/record kinds as forward-compatible additions
and must still impose their own command and overall deadlines.

The repository's bounded host parser is `tools/run_max31865_hil.py`; its
offline contract tests are `tools/test_run_max31865_hil_parser.py`. The runner
sends ordinary CLI commands directly and correlates the exact command/job IDs.
Its default commands only observe the device after CLI startup. Conversion,
fault-cycle, stress, stream and DRDY-acknowledging dump commands require
explicit flags. All evidence awaits human review. See
[Testing](TESTING.md) for capture commands and acceptance criteria.

Human and machine output expose explicit status; neither mode converts a failed
sample into valid temperature data. ANSI coloring is not required by the
machine contract.

## Diagnostic side effects

`reg read addr [length]` emits one named register record per returned byte. Any
successful single or span read containing RTD register 01h or 02h emits an
explicit warning because that read acknowledges DRDY high. `reg dump` reads the
same RTD registers and emits its own acknowledgement warning.
`reg test confirm` writes the low threshold LSB and attempts to restore and
verify the desired image. Raw CONFIG writes reject automatic conversion (D6)
and command bits D5 and D3:D1. Use the sampling and fault commands for these.

`reg defaults confirm` restores the defined writable power-on fields and
requests a latch clear. It does not reset the chip. The driver writes FFFEh
for the high threshold. This matches the defined bits of the FFFFh power-on
value because verification ignores D0 (Rev. 3, Tables 1 and 6). A persistent
voltage fault can immediately reassert D2 (p. 14). Run `faults` after `reg defaults confirm`
or `fault-clear confirm` to check the latch.

Fault-cycle and cable-fault limitations in
[the hardware guide](HARDWARE_BRINGUP.md) remain applicable to CLI
results. A decoded fault is evidence from the device, not a complete system
safety diagnosis.
