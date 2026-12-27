# MAX31865 documentation

## Integration guides

- [API overview](api-overview.md)
- [Architecture and ownership](ARCHITECTURE.md)
- [Arduino integration](ARDUINO.md)
- [Arduino diagnostic CLI](CLI.md)
- [ESP-IDF callback integration](ESP_IDF.md)
- [Hardware bringup](HARDWARE_BRINGUP.md)
- [Data-sheet audit](DATASHEET_AUDIT.md)
- [Testing](TESTING.md)
- [Known limitations](KNOWN_LIMITATIONS.md)
- [Repository contract](repository-contract.md)

## Audit findings

The continuous sampling defect found at `153c3d7` was fixed in `355ef50`.
The follow-up in `ba90938` aligned voltage-fault timing across read paths.
[CI for that revision](https://github.com/janhavelka/MAX31865/actions/runs/52132714301)
passed all 17 jobs. Hardware qualification remains open.

| Finding | Disposition | Evidence |
| --- | --- | --- |
| [Continuous sampling without DRDY](https://github.com/janhavelka/MAX31865/blob/main/docs/functional-audit-2026-12-25.md) | Fixed, unreleased | Both filter settings return `NoData` on the duplicate poll and deliver the next conversion once. |
| [Retained port](https://github.com/janhavelka/MAX31865/blob/main/docs/RETAINED_BRANCH_AUDIT.md) | No cherry-pick | The four unique commits cover superseded interfaces, an archived example and an identical wrapper. |
| [R1 and the ESP-IDF polling audit](ESP_IDF.md#esp-idf-601-polling-audit) | Integration constraint | ESP-IDF 6.0.1 on S3 can wait before clocking. The [proposed example](https://github.com/janhavelka/MAX31865/blob/main/docs/archive/native-esp-idf/README.md) is outside the shipped core. |
| [R2 and hardware acceptance](TESTING.md) | Evidence pending | The required board matrix has no committed acceptance evidence. |
| [Data-sheet audit](DATASHEET_AUDIT.md) | Documentation corrections | Register mappings and conversion maxima stand. The review distinguishes driver timing choices from specified limits and identifies the source of the default coefficients. |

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
