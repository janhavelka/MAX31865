# Examples

Arduino examples for ESP32-S3 and ESP32-S2. An application on ESP-IDF supplies
its own SPI callbacks, see the [ESP-IDF guide](https://github.com/janhavelka/MAX31865/blob/main/docs/ESP_IDF.md).

| Example | Environments | Purpose |
| --- | --- | --- |
| `01_basic_bringup` | `ex_bringup_s3`, `ex_bringup_s2` | Start, compare the settings, show the health. |
| `02_continuous_sampling` | `ex_continuous_s3`, `ex_continuous_s2` | Measure all the time and poll in `loop()`. |
| `03_one_shot` | `ex_one_shot_s3`, `ex_one_shot_s2` | One measurement at a time. |
| `04_fault_diagnostics` | `ex_fault_diagnostics_s3`, `ex_fault_diagnostics_s2` | Thresholds and fault cycles. |
| `05_rtd_configuration` | `ex_rtd_configuration_s3`, `ex_rtd_configuration_s2` | Components, coefficients and conversion. |
| `06_diagnostic_cli` | `ex_diagnostic_s3`, `ex_diagnostic_s2` | Console with a command for each function of the driver. |

`common/BoardConfig.h` holds pins, wire mode, notch, RREF, R0 and input filter
RC for all of them. Set these values before you flash an example.

```powershell
.\scripts\pio.cmd run -e ex_diagnostic_s3 -t upload
.\scripts\pio.cmd device monitor -e ex_diagnostic_s3
```

| | ESP32-S3 | ESP32-S2 |
| --- | --- | --- |
| USB port of the program | USB Serial/JTAG | USB CDC with TinyUSB |
| RTS | off | off |
| DTR | off | on, the port sends nothing without it |

`platformio.ini` sets this for its monitor. Another monitor needs the same
values, 115200 baud and LF at the end of a line. The examples 01 to 05 wait 2 s
before the first line, so that a monitor can open the port. The console does
not wait, `result` and `status` show what happened.
