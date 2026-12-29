# Archived native ESP-IDF proposal

The proposal covered an example-owned SPI adapter followed by a native
diagnostic application and target builds. Work stopped at the 2026-12-01
SDK audit. Neither the adapter nor the example ships with this library.
The [original plans](https://github.com/janhavelka/MAX31865/tree/c6df09b24b95a5e9ddcbf4a62354b321362d5176/docs/archive/native-esp-idf)
are retained in Git history.

In ESP-IDF 6.0.1 on ESP32-S3 the driver waits for configuration
acknowledgement before starting the SPI clock. The loop has no software
deadline. The host probe measured no physical stall duration. A queued
transaction may also outlive a timed-out caller. See the
[SDK source and host probe](../../ESP_IDF.md#esp-idf-601-polling-audit).

Reopening the proposal requires evidence that a transfer can return within
the remaining operation budget with the transaction complete, CS safe to
release and the caller's buffers safe to reuse. The [branch review](../../RETAINED_BRANCH_AUDIT.md)
records the integration decision. [Hardware qualification](../../TESTING.md#required-hil-matrix)
remains open.
