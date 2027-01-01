# MAX31865

A synchronous C++17 driver for the MAX31865 RTD-to-digital converter.
It supports PT100, PT1000 and custom RTDs, 2-, 3- and 4-wire connections,
50/60 Hz filtering, one-shot and continuous sampling, and fault diagnostics.

- **Arduino on ESP32-S2/S3** uses the included SPI adapter. Six PlatformIO
  examples cover setup, measurement and diagnostics.
- **ESP-IDF** uses the core component with application-supplied SPI, GPIO
  and timing callbacks. See the [callback contract and SDK polling limits](https://github.com/janhavelka/MAX31865/blob/main/docs/ESP_IDF.md).

**Release status.** `1.0.0` is the planned first release. Host tests, installed
consumer checks and Arduino builds cover software integration. Hardware
qualification and release approval remain open.

## First reading on Arduino

1. Check the wiring and set the pins, wire mode, notch frequency, measured
   reference resistance, RTD nominal resistance and input filter RC in
   `examples/common/BoardConfig.h`. All examples use this file.
2. Build the register check first. On Windows run
   `.\scripts\pio.cmd run -e ex_bringup_s3` or select `ex_bringup_s2`.
   It checks the configuration and prints health without taking a temperature.
3. For temperature readings, build `ex_one_shot_s3` or `ex_one_shot_s2`.
   The examples use SPI mode 1 at 1 MHz and 115200 baud serial output.
   Building alone does not flash a board.

The examples specify a 1000 µs filter RC. The library default is 100 µs.
Use the fitted value. Above 100 µs the driver requires manual fault detection.
See the [Arduino guide](https://github.com/janhavelka/MAX31865/blob/main/docs/ARDUINO.md)
for CS startup and settling, and the [bring-up guide](https://github.com/janhavelka/MAX31865/blob/main/docs/HARDWARE_BRINGUP.md)
for analyzer checks.

This sketch takes a single reading on a dedicated SPI bus. The example
uses a four-wire PT100 and no DRDY pin. Replace the wiring and component
values before use.

```cpp
#include <Arduino.h>
#include <SPI.h>
#include "MAX31865/ArduinoBackend.h"
#include "MAX31865/MAX31865.h"

MAX31865ArduinoBackend backend;
MAX31865 rtd;

void setup() {
  Serial.begin(115200);
  const MAX31865Pins pins{12, 13, 11, 10, MAX31865_PIN_UNUSED};
  if (!SPI.begin(pins.sck, pins.miso, pins.mosi, MAX31865_PIN_UNUSED)) {
    Serial.println("SPI setup failed");
    return;
  }

  const SPISettings settings(1000000U, MSBFIRST, SPI_MODE1);
  MAX31865Status status =
      max31865ArduinoBackendBind(backend, SPI, settings, 1000000U, pins);
  if (status.ok()) {
    status = max31865ArduinoConfigureControlPins(backend);
  }
  if (status.ok()) {
    MAX31865BeginConfig config = max31865DefaultBeginConfig();
    config.transport = max31865ArduinoTransport(backend);
    config.initialDeviceConfig.wireMode = MAX31865WireMode::FourWire;
    config.initialDeviceConfig.filter = MAX31865Filter::Hz60;
    config.rtd.referenceResistorOhms = 400.0F;
    config.rtd.nominalResistanceOhms = 100.0F;
    config.rtd.inputFilterTimeConstantUs = 1000U;
    status = rtd.begin(config);
  }

  MAX31865Sample sample{};
  if (status.ok()) {
    status = rtd.readOneShot(sample, 250U);
  }
  if (status.ok()) {
    Serial.println(sample.temperatureC);
  } else {
    Serial.println(status.msg);
  }
}

void loop() {}
```

A readiness timeout can leave a one-shot armed. Use `readSingle()` to
finish it or `stop()` to wait for and discard it. See `03_one_shot` for a
repeated acquisition example.

## Choosing a read operation

| Goal | API | What to expect |
| --- | --- | --- |
| Take one fresh measurement | `readOneShot(sample, timeoutMs)` | One deadline covers bias settling, conversion, read and idle restore. |
| Poll from an application loop | `startContinuous(timeoutMs)`, then `poll(sample)` | `NoData` when no fresh result is ready. |
| Check without consuming | `dataReady(ready)` | One readiness check. `tick(nowMs)` only advances local timing. |
| Consume an armed result | `readSingle(sample, timeoutMs)` | A zero timeout checks once without sleeping. |
| Inspect buffered data | `readSample(sample)` | Can repeat a result and acknowledge DRDY. Rejected while a one-shot is armed. |

With DRDY wired, only a low pin proves readiness. If it stays high for two
conversions, reads return `DrdyTimeout`. Without DRDY, continuous
sampling uses the following millisecond limits.

| Notch | First eligible read | Later hardware maximum | Earliest fresh read after consuming a frame |
| --- | --- | --- | --- |
| 60 Hz | 56 ms | 17.6 ms | 19 ms later |
| 50 Hz | 67 ms | 21 ms | 22 ms later |

The driver rounds up to whole milliseconds and adds a 1 ms clock guard.
An immediate read also restarts the guard. Repeating it too often can
postpone fresh reads indefinitely.
`overrunCount` estimates missed periods on the original 18/21 ms schedule.
Call `tick()` or check readiness at intervals shorter than 2^31 ms
(about 24.9 days). The [data-sheet audit](https://github.com/janhavelka/MAX31865/blob/main/docs/DATASHEET_AUDIT.md)
explains these choices against [MAX31865 Rev. 3, pp. 3–4, Note 5](https://www.analog.com/media/en/technical-documentation/data-sheets/MAX31865.pdf).

## Ownership and fault handling

- Keep the SPI object, adapter and callback resources alive until `end()`.
  Serialize each instance across whole calls and arbitrate every client of
  a shared SPI host. The driver has no worker task and is unsafe in an ISR.
- Check every `MAX31865Status` before using a sample. A `DeviceFault` frame
  can contain diagnostic fields without a valid temperature. `health()`
  returns a snapshot without I/O.
- `probe()` checks configuration and faults in `Ready` or `Fault`. It
  preserves counters and last-operation status. A mismatch or loss of CS
  control can put the driver in `Fault`. The chip has no identification register.
- A voltage fault can halt conversions beyond their normal limits. The
  driver checks latched D2 and waits a full first interval after observing
  it clear in continuous mode without DRDY.
- Check `stop(timeoutMs)` before releasing the bus. A successful stop
  restores idle bias. `end()` and destruction perform no I/O.
- Successful `recover(timeoutMs)` returns to `Ready` with acquisition disarmed.
- Call `invalidateDeviceState()` after the converter lost power or could have,
  for example after a brownout or when its supply was switched. The driver
  cannot see this in time. Then call `recover(timeoutMs)`.

## Examples and verification

| Example | Purpose |
| --- | --- |
| `01_basic_bringup` | Bind SPI, check configuration and print health. |
| `02_continuous_sampling` | Poll from the application loop. |
| `03_one_shot` | Take bounded single measurements. |
| `04_fault_diagnostics` | Set thresholds and run fault detection. |
| `05_rtd_configuration` | Set RTD scaling and test conversion helpers. |
| `06_diagnostic_cli` | Run the [diagnostic console](https://github.com/janhavelka/MAX31865/blob/main/docs/CLI.md). |

The [example guide](https://github.com/janhavelka/MAX31865/blob/main/examples/README.md)
says how to build them and how to open the serial monitor.

Run `python tools/run_native_suite.py` from the repository root for the host
suite. The [testing guide](https://github.com/janhavelka/MAX31865/blob/main/docs/TESTING.md)
lists the static checks, sanitizers, package checks, documentation build,
Arduino targets and hardware matrix.

### Commands of the diagnostic console

`probe` compares the settings in the chip with those of the driver. It finds a
restart of the chip, which the driver itself does not notice in `Ready`.

<!-- commands: python tools/run_native_cli_tests.py --update -->
```text
=== MAX31865 CLI Help ===
[console]
  help [group|command]             - [cached] List commands or explain one
  version                          - [cached] Library, commit, framework, board
  status                           - [cached] Last known state of driver and job
  result                           - [cached] End of the last command that was not cached
  cancel                           - [cached] Stop the running job
  color <on|off>                   - [cached] Colour of the text for people
  timeout                          - [cached] Limit of one driver call
  timeout <ms:1..86400000>         - [setting] Set it, a one-shot needs about 80 ms
  wiring                           - [cached] Pins and SPI clock of this program
[measure]
  read                             - [clears] New conversion, or the next result while the chip measures
  start                            - [setting] Measure all the time, VBIAS on
  trigger                          - [setting] Start one conversion and do not wait
  ready                            - [read] Is there a new result?
  poll                             - [clears] Take the new result, NoData if there is none
  latest                           - [clears] Read the result registers now, the value may be old
  stop                             - [setting] End measuring, VBIAS as set with bias
[chip]
  init                             - [setting] Write the settings of the start and forget all changes
  recover                          - [setting] Stop, write the settings again and compare. After end as init
  probe                            - [read] Compare chip and driver, also finds a restart of the chip
  config                           - [read] Read all settings from the chip
  settings                         - [cached] Settings and components that the driver uses
  timing                           - [cached] Conversion and settling times
  health                           - [cached] Counters and last times of the driver
  stats reset                      - [setting] Set the counters of health to zero
  offline                          - [cached] How many failures in a row mean OFFLINE
  offline <failures:1..255>        - [setting] OFFLINE after so many in a row
  invalidate                       - [setting] Tell the driver that the chip can have restarted
  end                              - [setting] Forget the chip without a transfer, use stop before
[set]
  bias <on|off>                    - [setting] VBIAS between conversions
  wire <2|3|4>                     - [setting] Wires of the sensor
  wire <2|3|4> <50|60>             - [setting] Wires and notch in one write
  filter <50|60>                   - [setting] Notch in Hz
  apply <wire:2|3|4> <50|60> <bias:on|off> <low:0..32767> <high:0..32767> - [setting] All at once
[thresholds]
  thresholds raw <low:0..32767> <high:0..32767> - [setting] Fault thresholds as codes
  thresholds ohm <low:0.000..10000.000> <high:0.000..10000.000> - [setting] The same in ohm
  thresholds c <low:-273.150..2000.000> <high:-273.150..2000.000> - [setting] In degrees C
[sensor]
  rtd                              - [cached] Components that the driver uses
  rtd <rref:350.000..10000.000> <r0:0.001..10000.000> <tau_us:0..409000000> - [setting] Components
  rtd range <min_c:-273.150..2000.000> <max_c:-273.150..2000.000> - [setting] Lowest, highest C
  cvd <a:float> <b:float> <c:float> - [setting] Coefficients of the sensor
[convert]
  convert code <0..32767>          - [cached] Code to ohm and C
  convert ohm <0.000..10000.000>   - [cached] Resistance to code and C
  convert c <-273.150..2000.000>   - [cached] Temperature to ohm and code
[fault]
  flags                            - [read] Read the fault status, it stays latched
  fault-clear                      - [clears] Clear the latch and read it again
  fault-auto                       - [setting] Automatic fault cycle, RC up to 100 us
  fault-manual                     - [setting] Fault cycle with the timing for a larger RC
[reg]
  reg read <addr:0..7>             - [clears] Read one, 1 and 2 take the result
  reg read <addr:0..7> <count:1..8> - [clears] Read several
  reg dump                         - [clears] Read all, takes the result
  reg write <addr:0..7> <value:0..255> - [setting] Write 0 or 3 to 6
  reg verify <addr:0..7> <value:0..255> - [setting] Write and show what it holds
  reg defaults                     - [setting] Write the power-on values, clear the fault latch
[driver]
  driver probe                     - [read] As probe, but a difference puts the driver into Fault
  driver config                    - [read] As config, a difference puts it into Fault
  driver thresholds <raw|ohm|c>    - [read] The thresholds alone, the same rule
[tests]
  stress <count:1..100000>         - [setting] One-shots, one row for 100
  stream <count:1..100000> <pause_ms:0..60000> - [setting] Measure all the time, one row each
  selftest                         - [setting] Write a pattern, compare it, put the old value back
```

[API overview](https://github.com/janhavelka/MAX31865/blob/main/docs/api-overview.md)
· [Architecture](https://github.com/janhavelka/MAX31865/blob/main/docs/ARCHITECTURE.md)
· [Known limitations](https://github.com/janhavelka/MAX31865/blob/main/docs/KNOWN_LIMITATIONS.md)
· [Documentation index](https://github.com/janhavelka/MAX31865/blob/main/docs/README.md)
