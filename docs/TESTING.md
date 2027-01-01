# Testing

## Static and native gates

Install Doxygen and Graphviz (`dot`) before generating the documentation.
CI uses Doxygen 1.9.8 and treats documentation warnings as errors. The
package check requires PlatformIO Core 6.1.19 and uses `scripts/pio.cmd`
on Windows.

```bash
python scripts/generate_version.py --check
python tools/check_transport_contract.py
python tools/check_core_timing_guard.py
python tools/check_framework_boundaries.py
python tools/check_deleted_api.py
python tools/check_cli_contract.py
python tools/testkit/check_copy.py
python tools/check_version_metadata.py
python tools/check_header_hygiene.py
python tools/check_firmware_integration_contract.py
python tools/testkit/check_results.py
python tools/run_max31865_hil.py --bench docs/hil/bench.example.json --dry-run --full
python tools/run_native_hil_tests.py
python tools/run_native_suite.py
python tools/run_native_suite.py --sanitizer address
python tools/run_native_suite.py --sanitizer undefined
python tools/check_packaged_consumer.py
doxygen Doxyfile
git diff --check
```

The native suite uses an independent device-side model and scripted callback
failures. It covers protocol framing, register image behavior, transport
deadlines, DRDY/elapsed readiness, conversion math, threshold encoding, fault
cycles, public API contracts, and health accounting. Sanitizers are additional
host evidence, not target/HIL evidence.

`python tools/run_native_cli_tests.py` runs the shipped console of example 06
with driver and device model. It lets every frame of every command fail once,
stops each job at every step, and restarts or removes the chip. It also compares
`test/console_transcript.txt` and the command list in `README.md`, and the
console must accept every command line in the documents. After a wanted change
run it with `--update` and check the difference. `check_cli_contract.py` fails
if a public function of the driver has no command.

`python tools/run_firmware_owner_fixture.py` compiles a consumer-neutral owner
around the real core and independent device model. Its
`FIRMWARE_OWNER_CALL_BUDGET_MS` is 20 ms, with a separate native scheduler
tolerance used only for the host contention assertion. The fixture proves DTO
publication only after valid data, whole-call instance serialization, the
instance-before-bus lock order, dedicated/shared host behavior, outer-deadline
clamping and post-return publication suppression, passive-health mapping, and
explicit-only recovery. It is an integration contract test, not target or HIL
evidence.

`tools/package_manifest.txt` lists the expected package paths. The gate
checks the selected source files and generated archive against this list
and rejects unsafe archive entries before extraction. It runs a native
begin/configure/read/probe/end consumer with a simulated device and compiles
both an Arduino consumer and a copy of the installed `06_diagnostic_cli` and
`common` example folders for ESP32-S2 and ESP32-S3 without repository-only
include paths.

The optional ESP-IDF polling probe compiles selected SDK functions on the
host using simulated ESP32-S2 and ESP32-S3 registers. The audit records the
pinned SDK revision, command and expected observations. [ESP-IDF polling audit](ESP_IDF.md)

## Arduino target builds

On Windows use the repository wrapper so the existing PlatformIO Core is used
without an implicit install or upgrade:

```powershell
.\scripts\pio.cmd run -e ex_bringup_s2 -e ex_bringup_s3 `
  -e ex_continuous_s2 -e ex_continuous_s3 `
  -e ex_one_shot_s2 -e ex_one_shot_s3 `
  -e ex_fault_diagnostics_s2 -e ex_fault_diagnostics_s3 `
  -e ex_rtd_configuration_s2 -e ex_rtd_configuration_s3 `
  -e ex_diagnostic_s2 -e ex_diagnostic_s3
```

The exact PlatformIO and pioarduino platform versions are pinned in repository
metadata/CI. Builds prove header/source integration for ESP32-S2/S3, not actual
GPIO suitability or connected hardware behavior.

## Required HIL matrix

- ESP32-S2 and ESP32-S3 representative boards.
- PT100 and PT1000/reference-resistor fixtures, plus precision-resistor points.
- 2-, 3-, and 4-wire connections.
- 50 Hz and 60 Hz filters; one-shot and continuous modes.
- DRDY connected and omitted.
- Open/short/reference/voltage fault injection and threshold equality edges.
- Shared-SPI contention with the application arbiter.
- Power cycling, explicit recovery, timeout/cleanup, and long-duration soak.
- Logic-analyzer checks of SPI mode, CS framing, 5 MHz maximum, and fault-cycle
  timing.

Retain raw evidence and review it independently before claiming hardware
validation or release readiness.

## Hardware runner

`tools/run_max31865_hil.py` tests a board with example 06 from the PC. The file
is a table of cases, the program behind it is a copied shared part in
`tools/testkit/`. The runner compares commit, version and board, and the
settings in the chip with those of the driver. Then it runs the cases, puts
back all settings and gives a verdict.

| Exit code | Verdict | Meaning |
| --- | --- | --- |
| 0 | `PASS` | Every case was good, and all settings are as before. |
| 1 | `FAIL` | Board, chip or library did something wrong. |
| 2 | `BLOCKED` | Nothing was tested, for example a wrong option or other firmware. |
| 3 | `INCONCLUSIVE` | Nobody can tell, for example after Ctrl+C or a lost port. |

### Without a board

```bash
python tools/run_max31865_hil.py --bench docs/hil/bench.example.json --dry-run --full
python tools/run_native_hil_tests.py
```

The first command lists what would be sent and what is not tested. The second
one runs the plan against the shipped console with the chip model. Then it
builds faults into copies of chip model, board and console, and none of these
runs may end with `PASS`. At last it stops runs with Ctrl+C, a lost port or
a killed runner, and everything must be put back. CI runs both.

### On a board

1. Wire the converter as in `examples/common/BoardConfig.h`, or change that
   file. Connect a sensor or a resistor with a known value.
2. Commit, then build and upload `ex_diagnostic_s3` or `ex_diagnostic_s2`. The
   runner accepts only firmware from a clean checkout with the same commit.
3. Copy `docs/hil/bench.example.json` to a place outside of the repository and
   change the fields below.
4. Install `pyserial` and close the serial monitor. A run needs nobody at the
   board and takes about one minute.

```powershell
python tools/run_max31865_hil.py --port COM6 --bench bench.json --framework arduino
python tools/run_max31865_hil.py --port COM6 --bench bench.json --framework arduino --full
python tools/run_max31865_hil.py --port COM6 --bench bench.json --framework arduino --full --soak-seconds 3600
```

Without `--full` only the cases without a write run. `--soak-seconds` makes the
two jobs `stress` and `stream` longer. It counts 500 ms for a sample, so a job
ends earlier: about 10 and 25 minutes for the 3600 s above. The plan fits the
shipped `OPERATION_TIMEOUT_MS` of 250. `--plan fast-rc` adds the automatic fault
cycle, only for an input filter RC up to 100 µs. `--help` shows all options.

| Field | What to write |
| --- | --- |
| `board` | The 6 digits that `version` shows as `board`. |
| `label` | The name on the board, so that a person finds it. |
| `target` | `esp32s3` or `esp32s2`, as `version` shows it. |
| `dtr` | `true` for the ESP32-S2, `false` for the ESP32-S3. |
| `part` | Marking of the chip, RREF, sensor. |
| `part_proof` | Stays `person`: the chip has no ID register, so you are the proof. |
| `supply_mv` | Measured supply of the chip. |
| `wiring` | Pins, DRDY wired or open, wires of the sensor, input filter RC. |
| `other_devices` | Other chips on the same SPI bus, or an empty list. |
| `ranges` | Lowest and highest good `res_mohm` and `temp_mc` of your sensor. Without them the values are not judged, and the result says so. |
| `off` | Stays `["recover"]`. If the runner cannot read the settings, it sends this to end the measuring and start the driver. |
| `operator` | Who did the run. |

The other fields stay as they are. After Ctrl+C during a conversion the verdict
is `FAIL` and not `INCONCLUSIVE`, because the driver refuses to read the settings
then. They are put back all the same. If `status` shows another state than
`Ready` before a run, type `recover` first. Else the run ends with `BLOCKED` or
`FAIL`.

The result is in `hil_logs/<run_id>/`, which Git ignores. `result.json` names
each case and all that was not tested. Store the newest full run as
`docs/hil/<run_id>.json`, then `tools/testkit/check_results.py` checks it in CI.
The repository has no result of a board yet.

A `PASS` covers the cases of the plan with one board and one sensor. It does not
replace the matrix above: an open or shorted sensor, a switched supply, a logic
analyzer and a reference for the temperature need a person.
