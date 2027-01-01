# MAX31865 documentation

## Integration guides

- [API overview](api-overview.md)
- [Architecture and ownership](ARCHITECTURE.md)
- [Arduino integration](ARDUINO.md)
- [Diagnostic console](CLI.md)
- [ESP-IDF callback integration](ESP_IDF.md)
- [Hardware bringup](HARDWARE_BRINGUP.md)
- [Data-sheet audit](DATASHEET_AUDIT.md)
- [Testing](TESTING.md)
- [Known limitations](KNOWN_LIMITATIONS.md)
- [Repository contract](repository-contract.md)

## Audit findings

The duplicate-sample fix and the later Arduino and deadline corrections
are on `main`. Hardware qualification remains open. The linked reviews
identify the revisions tested and the limits of the evidence.

| Finding | Disposition | Evidence |
| --- | --- | --- |
| [Continuous sampling without DRDY](https://github.com/janhavelka/MAX31865/blob/main/docs/functional-audit-2026-12-25.md) | Confirmed on `c3bb6b0`, fixed in `355ef50`, unreleased | The model reproduced the duplicate at both notch settings. On `e6549f4` the second poll returned `NoData`. The wired controls passed on both revisions. |
| [Arduino startup and settling](ARDUINO.md) | Fixed in `54a58cc` | The adapter registers CS before preloading HIGH and compensates for early wakeups. The core rechecks the budget before a fractional delay. |
| [Retained port](https://github.com/janhavelka/MAX31865/blob/main/docs/RETAINED_BRANCH_AUDIT.md) | No cherry-pick | The four commits contain a historical adapter that violates today's callback contract, checks for that example, superseded interfaces and an identical wrapper. |
| [ESP-IDF polling](https://github.com/janhavelka/MAX31865/blob/main/docs/ESP_IDF.md#esp-idf-601-polling-audit) | Keep the proposed adapter archived | The 6.0.1 S3 configuration loop has no software deadline. Four simulated register tests verified call order only. The shipped core uses application callbacks. |
| [Hardware acceptance](https://github.com/janhavelka/MAX31865/blob/main/docs/TESTING.md#required-hil-matrix) | Open evidence gap | Neither branch supplies reviewed board results. A `PASS` of the [hardware runner](TESTING.md#hardware-runner) covers only its own cases. There is no reported board failure. |
| [Data-sheet audit](DATASHEET_AUDIT.md) | Corrected documentation | Register mappings and conversion maxima stand. The source notes overstated several typical values as limits. Threshold equality remains a hardware question. |

### Findings that needed qualification

| Claim | Review decision |
| --- | --- |
| [Duplicate sample controls](https://github.com/janhavelka/MAX31865/blob/main/docs/functional-audit-2026-12-25.md#which-observations-count-as-duplicates) | The fresh-read variants share one cause. Equal codes, repeated immediate reads and a timeout followed by a single publication do not establish duplicate fresh samples. |
| [Missed conversions during a voltage fault](https://github.com/janhavelka/MAX31865/blob/main/docs/ARCHITECTURE.md#sampling-freshness) | `ba90938` accounts for nominal periods until software observes D2. The count cannot measure the onset or duration of the physical fault. |
| [SPI timing](https://github.com/janhavelka/MAX31865/blob/main/docs/DATASHEET_AUDIT.md#spi-audit) | CS rising triggers a one-shot and supplies the automatic fault-cycle timing reference. Rev. 3 gives no general rule that every command commits on that edge. |
| [Fault-cycle timing](https://github.com/janhavelka/MAX31865/blob/main/docs/DATASHEET_AUDIT.md#conversion-and-settling-audit) | The two 200 us manual waits follow Figure 4. Only the automatic fault cycle has a specified 600 us maximum. |
| [Scaling and coefficients](https://github.com/janhavelka/MAX31865/blob/main/docs/DATASHEET_AUDIT.md#scaling-and-cvd-audit) | The default matches Rev. 3. The difference from IEC 60751:2022 clause 4.2 is below 0.0002 code in the cited PT100 example. |
| [Diagnostic side effects](https://github.com/janhavelka/MAX31865/blob/main/docs/DATASHEET_AUDIT.md#fault-and-diagnostic-audit) | A read-only probe can still change lifecycle state. A register dump can acknowledge DRDY but returns `Busy` during managed acquisition. |
| [Threshold equality](https://github.com/janhavelka/MAX31865/blob/main/docs/DATASHEET_AUDIT.md#fault-and-diagnostic-audit) | The model follows the inclusive prose. The flowchart uses strict comparisons. Verify both boundaries on hardware. |
| [Open RTDIN+ lead](https://github.com/janhavelka/MAX31865/blob/main/docs/HARDWARE_BRINGUP.md#before-power) | A floating input can evade a threshold in three- or four-wire circuits. The suggested pull-up needs validation on the actual board. |
| [Source discrepancies](https://github.com/janhavelka/MAX31865/blob/main/docs/extracted-md/08_variant_differences_and_open_questions.md#cross-document-conflicts-and-ambiguities) | The source notes give an individual decision for each of eight discrepancies and distinguish them from 22 limits on what the references establish. |

### Verification history

On 2026-12-29 the [initial review](https://github.com/janhavelka/MAX31865/actions/runs/52135214641)
checked `e6549f4`. The follow-up started from `5753128` and verified the
[fixes in `54a58cc`](https://github.com/janhavelka/MAX31865/commit/54a58ccef84e8f4619d1071855dbc9b93db817a6).
All 12 native runners and [17 CI jobs](https://github.com/janhavelka/MAX31865/actions/runs/52509972010)
passed at that revision. A separate replay reproduced the duplicate on
`c3bb6b0`. The [offset sweep](https://github.com/janhavelka/MAX31865/blob/main/docs/functional-audit-2026-12-25.md#results-on-e6549f4)
passed 624 traces covering 3,120 guarded intervals on the fixed code.
These were host tests and builds. CS edges, settling times and converter
behavior still need board measurements.

## Source references

The `extracted-md/` directory contains curated source notes. The
`pdf-extracted-md/` directory contains raw extraction output and is not a
normative API guide. Local source copies are retained under `source-pdfs/`, and
`vendor-reference-code/` is comparison material rather than production code.

The device authority is the official Analog Devices
[product page](https://www.analog.com/en/products/max31865.html) and
[Rev. 3 data sheet](https://www.analog.com/media/en/technical-documentation/data-sheets/MAX31865.pdf).
If a guide conflicts with the current data sheet, the data sheet and a reviewed
code/test update take precedence.

Doxygen output is generated locally under `docs/doxygen/` and must not be
edited by hand.
