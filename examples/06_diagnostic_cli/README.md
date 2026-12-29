# MAX31865 diagnostic CLI

Review the pin assignments, wire mode, notch, reference resistor, RTD and
input filter RC in `DiagnosticConfig.h` before flashing. This standalone
example uses the installed MAX31865 library and Arduino SPI support.
It owns the SPI setup and advances work from `loop()`. With DRDY wired,
a stuck high input prevents fresh reads even after the expected conversion
time has passed.

## First checks

Open the serial console at 115200 baud. Use `help` or `help <command>`
to check arguments. Enter `confirm` as the last token when the displayed
syntax requires it. For example, `one 250 confirm` runs one complete
one-shot with a 250 ms budget.

- `version` reports build and target information. `wiring` shows startup
  pins, SPI clocks, wire mode and filter. Use `settings` for live settings.
- `timeout [milliseconds]` shows or changes the CLI default. `telemetry`
  reports uptime and optional free heap.
- `poll` and `wait` can consume a result and restore the idle configuration
  after a one-shot without confirmation. `read` reads buffered RTD data
  immediately and can repeat a previous result.
- `reg read addr [length]` and `reg dump` are idle diagnostics. Reading
  either RTD byte (01h or 02h) acknowledges DRDY.

Check that `stop confirm` succeeds before ending an active acquisition.
`end confirm` releases local state without stopping the converter. The
example's 1000 µs filter RC requires `fault-manual confirm`.

## Jobs and machine output

`stream` targets a number of successful continuous samples with a finite
attempt limit. `stress` counts one-shot attempts. Each service step makes
at most one sample attempt. Use `job` for progress and `cancel confirm`
for bounded cleanup.

`format machine` enables typed `REC` records. Match `COMMAND_BEGIN` and
`COMMAND_END` by command ID, including on rejected commands. Jobs add
`JOB_BEGIN` and `JOB_END`. See the [CLI guide](https://github.com/janhavelka/MAX31865/blob/main/docs/CLI.md)
for the command table, timing rules and record formats.
