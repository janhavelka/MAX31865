# ESP-IDF callback integration

ESP-IDF applications can use the packaged C++17 core component. Your
application owns the SPI host, device and GPIOs. Supply a `MAX31865Transport`
with callbacks for SPI, manual CS, timing, optional DRDY and shared-bus
arbitration when needed. The repository's SPI adapter and diagnostic CLI
target Arduino. The native ESP-IDF adapter and CLI remain unimplemented.

The application adapter must provide:

- manual active-low CS control;
- one exact contiguous, MSB-first, full-duplex transfer of at most nine bytes,
  using SPI mode 1 or mode 3 at no more than 5 MHz;
- a modulo-2^32 millisecond clock, yielding millisecond sleep, and microsecond
  delay;
- optional microsecond sample clock;
- optional active-low DRDY read, declared consistently in capabilities;
- optional paired finite bus lock/unlock callbacks.

Set `spi_device_interface_config_t::spics_io_num` to `-1` before calling
`spi_bus_add_device`. Omitting this field from a zero-initialized configuration
selects GPIO0 for hardware CS. Drive the application's CS GPIO only through
`setChipSelect` so the core controls each edge.

The framework-neutral callback table carries no inspectable SPI-mode or clock
metadata. The application adapter must therefore enforce CPHA=1, MSB-first
ordering, and the `max31865_cmd::SPI_MAX_HZ` limit when it creates/configures
the IDF device handle; a successful core `begin()` cannot prove those external
electrical settings.

Map a terminal SPI failure to `SpiTransferFailed`, a CS failure to
`ChipSelectFailed`, and a DRDY failure to `GpioFailed`. Preserve the platform
error in `detail`. A shared-bus arbiter can report `BusLockTimeout` when its
finite acquisition attempt expires. Each callback makes one attempt. The
application owns retry and recovery. Use a yielding delay for `sleepMs` and
a bounded microsecond delay for `delayUs`.

For a shared SPI host, all device clients must use the same application arbiter.
The core passes the remaining operation budget to `lockBus` and holds a
successful lock through frame cleanup. `unlockBus` takes only the user
context. Multiple tasks calling one `MAX31865` object also need instance
serialization.

The root component metadata compiles only the neutral core/protocol sources and
public headers. An application component that includes ESP-IDF SPI/GPIO APIs
adds its own `esp_driver_spi`, `esp_driver_gpio`, `esp_timer`, and FreeRTOS
dependencies. This separation prevents ESP-IDF or Arduino implementation types
from entering the installed core API.

Required integration acceptance includes native adapter tests, ESP32-S2/S3 IDF
target builds, logic-analyzer verification of mode/CS timings, DRDY behavior,
fault injection, and real RTD accuracy checks. Repository core tests alone do
not establish those results.

## ESP-IDF 6.0.1 polling audit

The proposed example would dedicate one host to one device, disable DMA and
hardware CS, and use 1–9 full-duplex bytes at an actual SCLK of 100 kHz to
5 MHz. At nine bytes, the 72 clocks take 720 µs at 100 kHz or 14.4 µs at
5 MHz. These figures cover only the time on the wire. The transport rule is
“if the selected primitive cannot honor that budget, the callback must not
claim that it can”. A zero budget permits one immediate attempt.

**The ESP32-S3 polling path can block before the first SPI clock.** In ESP-IDF
`v6.0.1` (`8c19b156084a0753687347cca1f5355782893533`), the terminal
polling wrapper calls start and end with `portMAX_DELAY`. Polling start
calls `spi_new_trans`, which calls `spi_hal_user_start` even with DMA
disabled. [Polling wrapper](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1462-L1471) · [Start](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1415-L1422) · [DMA branch and HAL call](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L830-L853)

The HAL applies the configuration before issuing the transfer command. On
S3, `spi_ll_apply_config` sets `cmd.update` and spins at line 286 until
hardware clears it. Only then can the driver set `cmd.usr` to start
clocking. The loop has no deadline. Even a single byte on an idle dedicated
host can block the owner before its first clock edge. Neither this loop nor
the subsequent completion loop yields, so a stuck peripheral can starve
lower-priority tasks, including IDLE on the same core. The core can check
elapsed time only after the callback returns. S2 has an empty configuration
helper. The S3 wait alone triggers the stop condition for the two-target
example. [HAL call order](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_hal_gpspi/spi_hal_iram.c#L226-L230) · [S3 wait and start](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_hal_gpspi/esp32s3/include/hal/spi_ll.h#L283-L308) · [S2 helper](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_hal_gpspi/esp32s2/include/hal/spi_ll.h#L288-L291)

Finite acquisition and polling-start waits are rejected in 6.0.1 and 6.1.
A finite polling-end wait starts too late to cover the S3 configuration
loop. On expiry it also returns before transaction cleanup and bus release.
A finite queued-result wait can expire while the driver still references
the transaction and its buffers. Returning to the core then would allow CS
deassertion and caller-buffer reuse before completion. The reviewed public
SPI master APIs provide no finite cancel-and-complete operation for this
case. [6.0.1 acquisition and start](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1317-L1381) · [Polling end and cleanup](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1433-L1456) · [Queue result and blocking transmit](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1279-L1306) · [6.1 source comparison](https://github.com/espressif/esp-idf/blob/fff9895c82d744c7237be8847347bdd1b07c6643/components/esp_driver_spi/src/gpspi/spi_master.c#L1304-L1368)

### Reproduce the register observation

From the library root, pass an ESP-IDF Git checkout containing the
`v6.0.1` commit to the optional host probe. It builds the three pinned HAL
and register functions for each target with simulated command registers.

```powershell
python tools/run_idf_polling_probe.py C:\esp\v6.0.1\esp-idf
```

On S3, the probe withholds acknowledgement for 32 register reads and observes
the start bit clear throughout. Releasing acknowledgement on the 33rd read
allows the start command to run. The test controls the acknowledgement time.
On S2 the start command runs with zero update reads. This records SDK control
flow on a host compiler. Target timing and physical behavior require hardware
evidence.
