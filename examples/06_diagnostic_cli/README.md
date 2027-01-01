# Diagnostic console

Check pins, wire mode, notch, reference resistor, RTD and input filter RC in
`../common/BoardConfig.h` before you flash the program. Outside of the
repository copy the folders `06_diagnostic_cli` and `common` side by side, for
example into `src`.

Open the monitor at 115200 baud, a line ends with LF:

```console
> help
> help read
> version
> probe
> read
```

- `status` and `settings` show what the driver knows, `config` and `probe` read
  the chip. `probe` is also the check for a restart of the chip.
- `read` makes a new conversion, `latest` reads the last value again.
- `start` measures all the time. Use `stop` before `end`, because `end` does not
  stop the chip.
- The 1000 µs input filter of the example needs `fault-manual`.
- `stress` and `stream` are jobs, `cancel` stops them.

The [console guide](https://github.com/janhavelka/MAX31865/blob/main/docs/CLI.md)
explains the answers, the tests and the records for a program.
