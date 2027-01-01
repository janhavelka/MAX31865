# Diagnostic console

`examples/06_diagnostic_cli` tests one MAX31865 from a serial monitor or a
script on Arduino. Every public function of the driver has a command. The [list of the commands](https://github.com/janhavelka/MAX31865/blob/main/README.md#commands-of-the-diagnostic-console)
is made from the program, and `help <command>` explains one.

- `examples/common/Max31865Console.cpp`: the commands. It has no Arduino code,
  the same source runs in the PC test.
- `examples/06_diagnostic_cli/main.cpp`: SPI and serial port.
- `examples/common/BoardConfig.h`: pins, wire mode, notch, RREF, R0 and input
  filter RC. Check all values before you flash the program.
- `examples/common/testkit/`: the console itself, a copy of a shared part. Do
  not edit it, `tools/testkit/check_copy.py` compares it.

## Start

Build `ex_diagnostic_s3` or `ex_diagnostic_s2` and open the monitor at 115200
baud. A line ends with LF. The program does not wait for a monitor.

The start writes CONFIG and both thresholds and clears latched faults. Its
answer is the first `init` line, and `version` shows it as `start_writes`. If
the setup of SPI or pins failed, `init` says so and the commands without a
transfer still work.

```console
> version
> status
> probe
> read
```

## Answers

Each command ends with one line, for example:

```text
[I] thresholds c: OK (0), detail=0, effect=changed, verified=yes
[E] wire: SpiTransferFailed (11), detail=0, effect=unknown, verified=no
```

| Word | Meaning |
| --- | --- |
| Name and number | `MAX31865Error` of the driver call. Names in capital letters with `(-)` come from the console, for example `BUSY` or `BAD_ARGUMENT`. |
| `effect` | `none`: nothing changed. `changed`: a frame changed the chip. `unknown`: a write frame failed, and nobody knows if the chip took it. |
| `verified` | `yes` if the registers were read back equal. `start` and `trigger` compare nothing. |
| `restored` | At the end of a test: `yes` if the settings in the chip are again those of the driver. |

Reading 01h or 02h sets DRDY high, so `read`, `poll`, `latest`, `reg read` and
`reg dump` report `changed` too.

`help` shows the class of each command: `cached` sends nothing to the chip,
`read` changes nothing, `clears` takes a result or clears flags, `setting`
changes the chip, the driver or its counters. No command asks for `confirm`: the chip has no
memory that keeps a value without power and switches nothing outside. `start`,
`trigger`, `bias on`, the tests and the fault cycles let the measuring current
of the chip flow through the sensor, as each measurement does.

`timeout` is the limit of one driver call. The console never repeats a call and
never calls `recover` by itself, except at the end of a test that failed.

## Measuring

`read` makes a new conversion. While the chip measures, it waits for the next
result. `latest` reads the result registers at once, the value may be old.
`poll` takes a result only if it is new, and `ready` only asks.

```console
> trigger
> ready
> read
> start
> read
> stop
```

`end` sends nothing, so use `stop` before it. The example has an input filter
of 1000 µs and needs `fault-manual`. `fault-auto` is only for an RC up to
100 µs. A decoded fault is a statement of the chip, see the limits in the
[hardware guide](HARDWARE_BRINGUP.md).

## Settings

`settings` shows what the driver wants, `config` reads what the chip holds and
shows the state of the driver.
A setting stays until `init`, which writes the settings of the start again.
The chip has one bit for 2 and 4 wires, so `config` shows for these two the
number that the driver has. `rtd`, `offline` and `timeout` without an argument
show their values.

The thresholds are codes in the chip. New components give the same codes
another meaning, so `rtd`, `rtd range` and `cvd` show the new values. Set the
thresholds again if they are no longer right.

```console
> settings
> config
> wire 3 50
> thresholds c -40 125
> rtd 402.5 100 1000
> thresholds c -40 125
```

`reg write` and `reg verify` write to registers 0 and 3 to 6. For CONFIG they
refuse the bits that start a conversion or a fault cycle, `start`, `trigger`,
`fault-auto` and `fault-manual` do that. `reg defaults` writes FFFEh to the
high threshold, its last bit has no function.

## Restart of the chip

The driver does not notice a restart of the chip in `Ready`. The next
conversions then run with the power-on thresholds, see the
[limitations](KNOWN_LIMITATIONS.md). `probe` finds it: it compares the
registers with the settings of the driver and says `match: no`. It does not
change the driver. `recover` writes the settings again and compares them. It
works in every state: it also ends a job or a measurement, and after `end` it
starts the driver as `init` does.

```console
> probe
> recover
```

After a restart during `start` use `recover`, not `stop`: `stop` compares the
settings and ends with `ProbeMismatch`. If you switched the supply yourself,
`invalidate` tells it to the driver, then use `recover`.

`driver probe`, `driver config` and `driver thresholds` are the calls of the
driver with the same purpose. A difference puts the driver into `Fault`.

A chip that is measuring refuses register reads with `Busy`. Use `stop` before
`config`, `probe` and `reg read`.

## Tests

```console
> selftest
> stress 100
> stream 10 100
```

- `selftest` writes a pattern to a threshold register and compares it.
- `stress` makes one-shots and shows the lowest and highest temperature of
  each 100.
- `stream` measures all the time and shows each result. The second number is a
  pause between two reads in ms.

A test starts only if the chip holds the settings of the driver. At its end,
also after an error or `cancel`, it stops the chip, compares the settings and
says `restored`.

`selftest`, `stress`, `stream` and a command that takes longer than 90 ms are
jobs. A job says `accepted` with its time limit. During a job only `cached`
commands run, the others end with `BUSY`. `status` names the job, `cancel` and
`recover` stop it. With a large input filter the driver itself waits long for VBIAS. A
`cancel` counts when that call has returned.

The results are observations, no proof of accuracy, reliability or safety.

## For a program

A line that starts with `@` gets only records:

```text
@<request> <boot> <command> *<crc32>
@1 - version *45b7ed8c
@2 5c1f09ae read *a29e355b
@R1 boot=5c1f09ae seq=2 req=2 type=row cmd=read index=0 sample=1 rtd_code=8192 res_mohm=100000 temp_mc=0 *f9031c1f
@R1 boot=5c1f09ae seq=3 req=2 type=done cmd=read code=OK detail=0 effect=changed rows=1 *a4b9d3ff
```

- `<request>` is a number that must grow. `<boot>` is a number that is new after
  each start of the board. The first request is `version` with `-`, its answer
  has the boot number.
- `<crc32>` has 8 hex digits and covers the line before the space and the star,
  with the `@`.
- Values are whole numbers in the unit of their key: `res_mohm`, `temp_mc`.
- `done` is the end of the command. After lost output `result` repeats the last
  end that was not `cached`.

`tools/run_max31865_hil.py` is such a program. It tests a board and gives a
verdict, see [Testing](TESTING.md#hardware-runner).
