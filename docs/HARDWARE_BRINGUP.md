# Hardware bringup

## Before power

1. Confirm the exact MAX31865 package orientation, exposed-pad/ground
   connections, 3.0-3.6 V supplies, and local 0.1 uF VDD/DVDD decoupling.
2. Review SCLK, SDI/MOSI, SDO/MISO, active-low CS, and optional active-low DRDY.
   The examples contain placeholder ESP32-S2/S3 pins only.
3. Confirm the 2-, 3-, or 4-wire RTD circuit against the official data-sheet
   application diagram. The software wire-mode bit alone cannot correct an
   incorrectly routed FORCE/RTDIN network. Only three-wire mode has a CONFIG
   bit; two-wire and four-wire both encode it clear and are distinguished by
   wiring plus the driver's retained desired enum. Set the example-owned
   `WIRE_MODE` constant to match.
4. Select the 50 or 60 Hz notch for the installation mains environment and set
   the example-owned `FILTER` constant explicitly.
5. Enter the measured precision RREF. The recommended range is 350 ohm to
   10 kohm; approximately four times RTD R0 is the device recommendation
   (400 ohm for PT100, 4 kohm for PT1000).
6. Calculate or measure the differential RTDIN input-filter time constant and
   enter it in `MAX31865RtdConfig`. The driver uses it for real settling and
   fault-cycle timing; it is not merely descriptive metadata.

In 3-/4-wire circuits a disconnected RTDIN+ lead leaves ADC+ floating, so the
reported code can depend on PCB/noise/temperature and may not cross a threshold.
When reliable full-scale indication is required, the data sheet recommends a
10 Mohm resistor from RTDIN+ to BIAS. Validate its effect on the actual board.

## First communication

Build `ex_bringup_s2` or `ex_bringup_s3`. Start at the example's 1 MHz,
MSB-first SPI mode 1. Check the following on a logic analyzer.

- Trace CS from reset through GPIO setup and the first frame. Check for
  unintended low pulses and confirm that CS stays high while idle.
- SCLK idles low and data changes and sampling follow mode 1.
- Address bit A7 is clear for reads and set for writes.
- Each frame is contiguous under one CS-low interval.
- SCLK is at or below 5 MHz and setup, hold and inactive minima are met.

Time a one-shot from the rising CS edge of the CONFIG write requesting it
(D5). Time automatic fault detection from the rising CS edge of its own
command (D3:D2 = 01). A CONFIG read showing
D3:D2 clear only establishes that the cycle finished by that read. See
the [data-sheet audit](DATASHEET_AUDIT.md).

`begin()` writes and verifies the managed image. A following `probe()` is
read-only and reports image consistency, not silicon identity. The device has no
ID register. An all-ones/all-zero bus can still require board-level diagnosis.

## Conversion checks

Run one-shot first. Verify VBIAS enable, at least `ceil(10.5 * RC) + 1 ms`
settling, then the expected maximum conversion interval: 55 ms for 60 Hz or
66 ms for 50 Hz. Compare raw code and resistance with precision-resistor inputs
before trusting temperature conversion.

For continuous mode, the first result uses the single-conversion maximum.
Later maxima are 17.6 ms at 60 Hz and 21 ms at 50 Hz
([Rev. 3, pp. 3–4, Note 5](DATASHEET_AUDIT.md)).
With DRDY wired, verify the pin goes low on completion and returns high
when RTD data is read. Without DRDY, the driver rounds 17.6 ms up to
18 ms and adds a 1 ms clock guard at either filter setting. Under
scheduler load, use the driver's millisecond clock to check that the
first fresh read waits at least 56/67 ms from start at 60/50 Hz. Check
that later fresh reads wait at least 19/22 ms after the last RTD read.

## Fault checks

Use known resistor/open/short fixtures and current-limited procedures. Confirm
all documented bits: high threshold, low threshold, REFIN high, REFIN low,
RTDIN low, and over/undervoltage. Faults are latched and a fresh cycle clears
old status first.

The driver requires manual detection above 100 us external RC. On a logic
analyzer, verify at least `200 us + 5 * RC` between the end of the manual
step-1 frame and the start of step 2. The 200 us comes from the two delays
in Figure 4. SPI edges alone cannot show when the internal FORCE- switch
actually opened. Check for another 200 us wait after step 2 before the
driver reads CONFIG to verify D3:D2 returned to zero (Rev. 3, Figure 4).

Threshold registers store a left-shifted 15-bit code; D0 of each threshold LSB
is don't-care. Verify high/low behavior around both boundaries on real silicon
before using a threshold as an alarm decision.

## Evidence

Record board revision, serial number, fitted RREF/RTD/filter values, wiring,
power supply, firmware version/commit, compiler environment, temperature
reference, analyzer traces, raw logs, test result, date, and reviewer. Target
compilation or a passing host model is not HIL evidence.

The [hardware runner](TESTING.md#hardware-runner) tests a board with example 06
and stores commit, answers and verdict. It cannot change the wires, so do the
fault checks above by hand in the console: open or short one lead, use
`fault-manual`, compare the bits, connect the lead, then use `fault-clear` and
`read`. Example 06 calls `begin()` at startup, which can clear latched faults
before the first command. The repository has no accepted board-run evidence.
