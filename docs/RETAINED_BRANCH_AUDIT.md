# Retained ESP-IDF port branch review

## Decision

Keep `origin/feature/idf-port` as a historical reference. No commit needs
to be cherry-picked. The current [core component](../CMakeLists.txt)
supports application-owned callbacks. The older adapter does not satisfy
the [transport contract](../include/MAX31865/Transport.h).

| Port commit | Change | Disposition |
| --- | --- | --- |
| `d0c2ba1` | Native adapter, project metadata and example | Main supplies a core component. The branch's adapter is incompatible with the current callbacks. R1 concerns a later proposal. |
| `57c8db7` | Native example checks | The checked example is absent on main. The [framework guard](../tools/check_framework_boundaries.py) checks the shipped scope. It cannot validate a native application. |
| `7b4bcf8` | Framework separation and migration API | The [neutral driver](../include/MAX31865/MAX31865.h) and [guarded Arduino adapter](../include/MAX31865/ArduinoBackend.h) supersede the port's interfaces. |
| `5263d90` | Windows PlatformIO wrapper | Identical file. Both tips resolve `scripts/pio.cmd` to Git blob `ae2bdba`. |

The [historical adapter](https://github.com/janhavelka/MAX31865/blob/5263d9032b0185604696f777ef136558a8e3eb6e/examples/esp_idf/basic/main/Max31865IdfSpi.cpp#L30-L54)
discards the timeout before calling `spi_device_polling_transmit()`.
Its DRDY callback returns false both for an unavailable pin and for a
high level. The [old application](https://github.com/janhavelka/MAX31865/blob/5263d9032b0185604696f777ef136558a8e3eb6e/examples/esp_idf/basic/main/main.cpp#L43-L60)
uses automatic CS and ignores the GPIO configuration result. The current
driver requires manual CS, a finite transfer and separate status and
pin level. These incompatibilities apply to the historical branch.

## R1 · Native adapter proposal archived

The 2026-12-01 [ESP-IDF 6.0.1 audit](ESP_IDF.md#esp-idf-601-polling-audit)
found no software deadline on the ESP32-S3 configuration wait. On
2026-12-29 all four [host probe cases](../test/idf_polling_probe.cpp)
passed against the pinned SDK. Simulated acknowledgement establishes
the order of operations only.

The [original adapter and diagnostic application plans](https://github.com/janhavelka/MAX31865/tree/c6df09b24b95a5e9ddcbf4a62354b321362d5176/docs/archive/native-esp-idf)
remain archived in Git history. Reopening requires evidence that every
transfer returns within its remaining budget with the transaction complete,
CS safe to release and the caller's buffers reusable, including on failure.

## R2 · Hardware acceptance open

The [hardware matrix](TESTING.md#required-hil-matrix) requires reviewed
measurements for the actual firmware, boards and fixtures. A successful
serial parse leaves [`hil_accepted` false](https://github.com/janhavelka/MAX31865/blob/54a58ccef84e8f4619d1071855dbc9b93db817a6/tools/run_max31865_hil.py).
Neither reviewed tip contains accepted results. The 20 offline tests at
`e6549f4` passed. At `54a58cc` the [parser suite](https://github.com/janhavelka/MAX31865/blob/54a58ccef84e8f4619d1071855dbc9b93db817a6/tools/test_run_max31865_hil_parser.py)
passed 21 cases, including a simulated successful serial session that
still requires hardware review.

## Comparison history

The merge base is `08c0e303078e33405a980057daf6b5a16f01c7eb`. The table
records counts at each comparison against the same port tip,
`5263d9032b0185604696f777ef136558a8e3eb6e`.

| Comparison | Main revision | Main-only commits | Port-only commits |
| --- | --- | ---: | ---: |
| 2026-10-23 | `4735704` | 5 | 4 |
| 2026-12-27 audit | `153c3d7` | 23 | 4 |
| 2026-12-27 cleanup review | `ba90938` | 27 | 4 |
| 2026-12-29 findings review | `e6549f4` | 29 | 4 |
| 2026-12-29 follow-up | `54a58cc` | 35 | 4 |

The [full historical comparison and verification log](https://github.com/janhavelka/MAX31865/blob/ba909389e03244c4e26a3d3550b6f91b9e65c031/docs/RETAINED_BRANCH_AUDIT.md)
includes the original snapshots and SDK observations. A commit ID alone
does not retain an unmerged commit. Preserve the port tip under a durable
ref or in a verified bundle before retiring the branch.

To compare new tips, fetch and inspect their changes with these commands.

```powershell
git fetch origin
git merge-base origin/main origin/feature/idf-port
git rev-list --left-right --count origin/main...origin/feature/idf-port
git log --oneline origin/main..origin/feature/idf-port
git diff --stat origin/main...origin/feature/idf-port
git diff origin/feature/idf-port origin/main -- scripts/pio.cmd
```
