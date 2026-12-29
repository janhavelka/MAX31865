# ESP-IDF callback integration

ESP-IDF applications can use the packaged C++17 core component. Your
application owns the SPI host, device and GPIOs. Supply a `MAX31865Transport`
with callbacks for SPI, manual CS, timing, optional DRDY and shared-bus
arbitration when needed. The bundled SPI adapter and diagnostic CLI target
Arduino. The polling audit below explains why the proposed native
ESP-IDF example remains archived.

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
`ChipSelectFailed`, and a DRDY failure to `GpioFailed`. Keep platform-specific
error handling in the adapter. A shared-bus arbiter can report `BusLockTimeout` when its
finite acquisition attempt expires. Each callback makes one attempt. The
application owns retry and recovery. Use a yielding delay for `sleepMs` and
a bounded microsecond delay for `delayUs`. Both must cover the requested
duration. Account for a partial first scheduler tick when timing settling.

For a shared SPI host, all device clients must use the same application arbiter.
The core passes the remaining operation budget to `lockBus` and holds a
successful lock through frame cleanup. `unlockBus` takes only the user
context. Multiple tasks calling one `MAX31865` object also need instance
serialization.

The root component registers only the two neutral core and protocol sources
and exposes the public headers. The application declares any dependencies its
adapter uses, such as `esp_driver_spi`, `esp_driver_gpio` or `esp_timer`.

Required integration acceptance includes native adapter tests, ESP32-S2/S3 IDF
target builds, logic-analyzer verification of mode/CS timings, DRDY behavior,
fault injection, and real RTD accuracy checks. Repository core tests alone do
not establish those results.

## ESP-IDF 6.0.1 polling audit

The proposed example would dedicate one host to one device, disable DMA and
hardware CS, and use 1–9 full-duplex bytes at an actual SCLK of 100 kHz to
5 MHz. At nine bytes, the 72 clocks take 720 µs at 100 kHz or 14.4 µs at
5 MHz. These figures cover only the time on the wire. The transfer callback
must finish within its remaining budget and release the caller's buffers
before returning, including on failure. A zero budget permits one immediate
attempt with no callback-owned waiting.

**The ESP32-S3 polling path has no software deadline for configuration
acknowledgement.** This prevents the proposed example from proving its
callback budget. The shipped component leaves SPI to the application.

In ESP-IDF `v6.0.1` (`8c19b156084a0753687347cca1f5355782893533`), the
polling wrapper calls start and end with `portMAX_DELAY`. Polling start
calls `spi_new_trans`, which calls `spi_hal_user_start` even with DMA
disabled. [Polling wrapper](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1462-L1471) · [Start](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1415-L1422) · [DMA branch and HAL call](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L830-L853)

The HAL applies the configuration before issuing the transfer command. On
S3, `spi_ll_apply_config` sets `cmd.update` and spins at line 286 until
hardware clears it. Only then can the driver set `cmd.usr` to start
clocking. The loop runs even for one byte on a dedicated host. If the
peripheral stops responding, the loop has no explicit yield and could
starve lower-priority tasks on that core. The host probe exercises
neither the scheduler nor a physical peripheral. S2 skips this particular
wait. Its end-to-end transfer time remains unproven.
[HAL call order](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_hal_gpspi/spi_hal_iram.c#L226-L230) · [S3 wait and start](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_hal_gpspi/esp32s3/include/hal/spi_ll.h#L283-L308) · [S2 helper](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_hal_gpspi/esp32s2/include/hal/spi_ll.h#L288-L291)

| Proposed timeout | Source finding | Consequence for the callback |
| --- | --- | --- |
| Bus acquisition | `spi_device_acquire_bus` accepts only `portMAX_DELAY` in [6.0.1](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1314-L1318) and [6.1](https://github.com/espressif/esp-idf/blob/fff9895c82d744c7237be8847347bdd1b07c6643/components/esp_driver_spi/src/gpspi/spi_master.c#L1301-L1305). | The SDK call cannot enforce a finite acquisition budget. |
| Polling start | `spi_device_polling_start` also requires `portMAX_DELAY` in [6.0.1](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1377-L1382) and [6.1](https://github.com/espressif/esp-idf/blob/fff9895c82d744c7237be8847347bdd1b07c6643/components/esp_driver_spi/src/gpspi/spi_master.c#L1364-L1369). | A caller cannot set a finite start timeout. |
| Polling end | The [6.0.1 timeout path](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1433-L1456) returns before cleanup. | The wait starts after configuration. Expiry proves neither completion nor bus release. |
| Queued result | The [6.0.1 result wait](https://github.com/espressif/esp-idf/blob/8c19b156084a0753687347cca1f5355782893533/components/esp_driver_spi/src/gpspi/spi_master.c#L1279-L1306) can expire with a transaction outstanding. | The caller cannot safely assume it may release CS or reuse the buffers. |

The reviewed SPI master APIs provide no finite cancel-and-complete
operation for this case. This conclusion applies to the paths and
versions above. The HAL probe below covers only 6.0.1 startup.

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
