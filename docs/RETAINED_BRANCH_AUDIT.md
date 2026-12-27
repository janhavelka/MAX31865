# Retained ESP-IDF port branch review

## Decision

Keep `origin/feature/idf-port` as a historical reference. No commit needs
to be cherry-picked. The current [core component](../CMakeLists.txt)
supports application-owned callbacks. The older adapter does not satisfy
the [transport contract](../include/MAX31865/Transport.h).

| Port commit | Change | Disposition |
| --- | --- | --- |
| `d0c2ba1` | Native adapter, project metadata and example | The component metadata is present on main. The adapter and example remain archived under R1. |
| `57c8db7` | Native example checks | Main checks the component and framework boundaries. There is no native example target. |
| `7b4bcf8` | Framework separation and migration API | The neutral driver and guarded Arduino adapter supersede the old interfaces. |
| `5263d90` | Windows PlatformIO wrapper | The wrapper is byte-identical on both branches. |

The [port's SPI transfer](https://github.com/janhavelka/MAX31865/blob/5263d9032b0185604696f777ef136558a8e3eb6e/examples/esp_idf/basic/main/Max31865IdfSpi.cpp#L30-L46)
discards its timeout argument. Its DRDY callback returns a Boolean, so it
cannot distinguish GPIO failure from a high pin. The [old application](https://github.com/janhavelka/MAX31865/blob/5263d9032b0185604696f777ef136558a8e3eb6e/examples/esp_idf/basic/main/main.cpp#L43)
uses automatic CS. The current driver owns CS timing and needs a status
plus the electrical pin level.

## R1 · Native adapter archived

The 2026-12-01 [ESP-IDF 6.0.1 audit](ESP_IDF.md#esp-idf-601-polling-audit)
found an unbounded pre-transfer wait on ESP32-S3. Four host probe cases
examined simulated registers on S2 and S3. They established the control
flow, without measuring a physical stall. The [archive](archive/native-esp-idf/README.md)
records what evidence would justify revisiting the adapter.

## R2 · Hardware acceptance open

The [hardware matrix](TESTING.md#required-hil-matrix) requires reviewed
measurements for the actual firmware, boards and fixtures. A successful
serial parse leaves `hil_accepted` false. The historical branch does not
supply this evidence.

## Comparison history

The merge base is `08c0e303078e33405a980057daf6b5a16f01c7eb`. The table
records counts at each comparison against the same port tip,
`5263d9032b0185604696f777ef136558a8e3eb6e`.

| Comparison | Main revision | Main-only commits | Port-only commits |
| --- | --- | ---: | ---: |
| 2026-10-23 | `4735704` | 5 | 4 |
| 2026-12-27 audit | `153c3d7` | 23 | 4 |
| 2026-12-27 cleanup review | `ba90938` | 27 | 4 |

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
