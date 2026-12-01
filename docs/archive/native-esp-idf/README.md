# Native ESP-IDF proposal archive

The 2026-12-01 source audit closed the investigation into using ESP-IDF 6.0.1
polling for a dedicated SPI host. On ESP32-S3 the driver can wait indefinitely
for a configuration update before the first clock edge. The proposed frame
length and SCLK limits therefore cannot bound the callback.
[SDK source and host probe](../../ESP_IDF.md#esp-idf-601-polling-audit)

| Archived proposal | Outcome |
| --- | --- |
| [01 · Native SPI adapter](01_NATIVE_ADAPTER.md) | The audit reached the specified stop condition before implementation. |
| [02 · Native diagnostic CLI, packaging and CI](02_NATIVE_APPLICATION_AND_CI.md) | Blocked by the missing adapter and its required ESP32-S2/S3 builds. |

Reopening the proposal requires a bounded SPI operation that returns with the transaction
complete and the caller's buffers safe to reuse. Board qualification remains
open. [Original decisions and verification rules](https://github.com/janhavelka/MAX31865/blob/b9b2bb28da0d07cf63a711fa5cd80309afd3628f/docs/prompts/README.md) · [Retained audit](../../RETAINED_BRANCH_AUDIT.md) · [Hardware bringup](../../HARDWARE_BRINGUP.md)
