# Arduino integration

Arduino types are confined to `MAX31865/ArduinoBackend.h`, its guarded source,
and examples. The application initializes and owns `SPIClass`; the library
never calls `SPI.begin()` or selects board pins.

Keep the backend and driver alive across `setup()` and `loop()`. Call this
helper from `setup()` and check its result before sampling. The pins and
default PT100 profile are examples. Review them against the fitted board.

```cpp
#include <SPI.h>
#include "MAX31865/ArduinoBackend.h"
#include "MAX31865/MAX31865.h"

MAX31865ArduinoBackend backend;
MAX31865 rtd;

MAX31865Status beginRtd() {
  const MAX31865Pins pins{12, 13, 11, 10, MAX31865_PIN_UNUSED};
  if (!SPI.begin(pins.sck, pins.miso, pins.mosi, MAX31865_PIN_UNUSED)) {
    return MAX31865Status::Error(MAX31865Error::InvalidState, "SPI setup failed");
  }
  const SPISettings settings(1000000U, MSBFIRST, SPI_MODE1);
  MAX31865Status status =
      max31865ArduinoBackendBind(backend, SPI, settings, 1000000U, pins);
  if (!status.ok()) return status;
  status = max31865ArduinoConfigureControlPins(backend);
  if (!status.ok()) return status;

  MAX31865BeginConfig config = max31865DefaultBeginConfig();
  config.transport = max31865ArduinoTransport(backend);
  config.initialDeviceConfig.wireMode = MAX31865WireMode::FourWire;
  config.initialDeviceConfig.filter = MAX31865Filter::Hz60;
  config.rtd.inputFilterTimeConstantUs = 1000U;  // Replace with the fitted RC.
  return rtd.begin(config);
}
```

On [Arduino-ESP32 3.3.11](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/SPI/src/SPI.cpp#L65-L136),
`SPI.begin()` returns false if bus startup or pin attachment fails.
Check it before binding. An already started bus returns true without
changing its pin assignments.

Binding borrows the SPI object and copies settings and pins without I/O.
The adapter rejects a zero clock or a value above 5 MHz.
It does not inspect the [platform-specific SPISettings fields](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/SPI/src/SPI.h#L35-L42).
Pass the same frequency to `SPISettings` and to the binding function.
SCK, MISO, MOSI, and active-low CS are required and distinct; DRDY may be
`MAX31865_PIN_UNUSED`. A successful bind or rebind clears `pinsConfigured`.
`max31865ArduinoConfigureControlPins()` selects `INPUT_PULLUP` for CS, writes
HIGH, then selects OUTPUT. [Arduino-ESP32 3.3.11 GPIO](https://github.com/espressif/arduino-esp32/blob/3.3.11/cores/esp32/esp32-hal-gpio.c#L109-L187)
requires GPIO registration before `digitalWrite()` can preload the latch.
DRDY uses a plain input. The helper leaves SCK/MISO/MOSI and any pins from
an earlier binding alone. Check CS on the board from reset through the first
frame. The GPIO calls provide no physical readback.

The backend is stable borrowed state after its transport is passed to driver
`begin()`. Do not bind, rebind, reconfigure, or directly mutate it until every
driver using that backend has called `end()` or has been destroyed. Transport
capabilities are copied when the table is made, while its callbacks continue to
dereference the backend; a live rebind would otherwise mix stale capabilities
with new pins, settings, or arbiter state.

Use MSB-first SPI mode 1 or mode 3 at no more than the data-sheet 5 MHz limit.
Examples use mode 1 at 1 MHz. Disable hardware CS so the core controls
each edge. CS rising triggers a requested one-shot and serves as the
timing reference for automatic fault detection.

On the pinned S2/S3 targets, [Arduino delay](https://github.com/espressif/arduino-esp32/blob/3.3.11/cores/esp32/esp32-hal-misc.c#L204-L216)
counts 1 ms scheduler ticks. The [first tick can be partial](https://www.freertos.org/Documentation/02-Kernel/05-RTOS-implementation-tutorial/02-Building-blocks/11-Tick-Resolution).
The adapter measures the elapsed microseconds and completes any missing
fraction of that tick once. This preserves the requested VBIAS and manual
fault-cycle waits. Allow for scheduling delays in the operation timeout.

Do not pass a transport to driver `begin()` before control-pin configuration
succeeds. If that precondition is violated, call `end()`, configure the backend,
create a fresh transport table, and begin again. `recover()` cannot repair an
adapter that was never configured.

## Shared SPI

`MAX31865ArduinoBusArbiter` is optional. Its callback table is copied, but its
`user` object is borrowed. `lock(user, remainingMs)` must make one finite attempt
and return `Ok` only after ownership; the backend calls `unlock` exactly once
after a successful lock. Every device client on the same SPI host must use the
same arbiter.

With no arbiter, the backend is valid only for a dedicated bus or one proven
bus-calling context. The backend calls `SPI.beginTransaction()` for device
settings. The application arbiter provides cross-task serialization.

Arduino SPI cannot report a wire-level error or cancel an in-flight transfer.
The configured clock and nine-byte maximum frame bound ordinary wire time.
The adapter passes the remaining time to the application arbiter.
With HAL locks enabled, [beginTransaction](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/SPI/src/SPI.cpp#L199-L216)
also takes an [internal lock](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/SPI/src/SPI.cpp#L28-L35)
with `portMAX_DELAY`. Neither that lock nor `transferBytes()` takes the
driver's timeout. The core can detect an overrun only after a callback
returns. A stuck MISO line can appear as a register mismatch.

## Example wiring

`examples/common/BoardConfig.h` contains example-only pins, physical RTD wire
mode, 50/60 Hz notch choice, measured RREF, RTD R0, and fitted filter RC. Review
all values for the actual board. It is not installed configuration and must not
become library policy.

The library defaults to 100 µs RC. Both example configuration headers
use 1000 µs, which requires the manual fault cycle. Set the RC from the
actual circuit before measuring.

The first five examples demonstrate focused lifecycle, continuous, one-shot,
fault, and RTD-configuration workflows. They create no task and use no dynamic
`String`; scheduling and failure policy remain visibly application-owned.
