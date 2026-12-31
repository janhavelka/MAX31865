# MAX31865 data-sheet and register audit

## Authority and currentness

The implementation was audited against Analog Devices'
[MAX31865 product page](https://www.analog.com/en/products/max31865.html) and
[MAX31865 RTD-to-Digital Converter, Rev. 3 (7/15)](https://www.analog.com/media/en/technical-documentation/data-sheets/MAX31865.pdf).
The 2026-12-29 review checked the original findings from `153c3d7` against
`e6549f4`, the native model and the product page, which still listed Rev. 3.
Page and table references below use that edition. A [follow-up review](README.md)
led to the CS startup and settling fixes in `54a58cc`. Hardware timing
and threshold equality still require [board measurements](TESTING.md).

ADI product-information notifications
[2571B](https://www.analog.com/media/en/pcn/pcn_2571b.pdf) and
[2571D](https://www.analog.com/media/en/pcn/pcn_2571d.pdf), dated 2026-04-20,
describe replacing static-shielding bags with carbon-coated shipping boxes
for affected reel shipments (p. 1 of each notice). Neither notice changes
the register or timing model.

The repository retains the audited Rev. 3 PDF and extracted notes under
`docs/source-pdfs/` and `docs/extracted-md/`. Official online documents remain
the release-time authority.

## Corrections to the source notes

The [electrical tables](https://github.com/janhavelka/MAX31865/blob/main/docs/extracted-md/03_electrical_and_timing.md)
now follow the column headings in the original PDF. Note 3 on p. 4
excludes typical values from the guarantee.

| Item | Disposition | Rev. 3 evidence |
| --- | --- | --- |
| RTDIN leakage | Maximum retracted | The three on-state temperature ranges list 2, 5 and 14 nA under TYP (p. 3). |
| Bias load regulation | Maximum retracted | 30 mV/mA is typical at up to 5.75 mA (p. 3). |
| ADC full-scale input | Column identified | The reference differential appears under TYP (p. 2). |
| ADC full-scale error and integral nonlinearity | Column identified | Both entries are typically ±1 LSB under their stated conditions (p. 3). |
| DRDY acknowledgement | Maximum retracted | 50 ns from address decode is typical. The table gives no maximum for this delay (p. 4). |

The [source comparison](https://github.com/janhavelka/MAX31865/blob/main/docs/extracted-md/08_variant_differences_and_open_questions.md#cross-document-conflicts-and-ambiguities)
reviews each apparent discrepancy and lists what the PDFs leave unspecified.

## Register map

The addresses, power-on values and fields agree with Rev. 3, Tables 1–7
(pp. 13–16) and `include/MAX31865/CommandTable.h`.

| Address | Register | POR | Access/side effect |
| --- | --- | --- | --- |
| 00h | CONFIG | 00h | Persistent VBIAS, auto, 3-wire, filter fields plus self-clearing/temporary one-shot, fault-cycle, and fault-clear commands. |
| 01h | RTD MSB | 00h | Read-only RTD data. Reading this byte can acknowledge DRDY. |
| 02h | RTD LSB/fault | 00h | RTD D7:D1, fault indicator D0. Reading this byte can also acknowledge DRDY. |
| 03h | High threshold MSB | FFh | Writable left-shifted 15-bit threshold. |
| 04h | High threshold LSB | FFh | D7:D1 defined; D0 don't-care. |
| 05h | Low threshold MSB | 00h | Writable left-shifted 15-bit threshold. |
| 06h | Low threshold LSB | 00h | D7:D1 defined; D0 don't-care. |
| 07h | FAULT_STATUS | 00h | Latched D7:D2 faults; D1:D0 don't-care. |

CONFIG mappings are D7 VBIAS, D6 automatic conversion, D5 one-shot, D4
three-wire, D3:D2 fault-cycle control, D1 fault clear, and D0 50 Hz selection
(clear selects 60 Hz). The implementation isolates command bits from the
persistent desired image and masks threshold D0 during readback verification.

The decoded fault mask is D7 high threshold, D6 low threshold, D5 REFIN- high,
D4 REFIN- low, D3 RTDIN- low, and D2 protected-input over/undervoltage.
D5:D3 use 85% of VBIAS as the comparison level. D4 and D3 are tested
with FORCE- open (p. 14 and Table 7).

## Chip functions and calls

Every documented function has a typed call or a reason. Raw register
access does not count. `tools/check_header_hygiene.py` compares this table
with the header and with the register and field constants.

| Function | Rev. 3 | Fields | Typed call or reason |
| --- | --- | --- | --- |
| Bias on or off | p. 13 | `REG_CONFIG`, `CONFIG_BIAS` | `setBias()`, `applyConfiguration()` |
| Continuous conversion | p. 13 | `CONFIG_AUTO` | `startContinuous()`, `stop()` |
| One-shot conversion | p. 13 | `CONFIG_ONE_SHOT` | `triggerSingleConversion()`, `readOneShot()` |
| Stop a running one-shot | p. 13 | | Not possible. The chip has no command for it. `stop()` waits for the end. |
| 2-, 3- or 4-wire connection | p. 13 | `CONFIG_3WIRE` | `setWireMode()` |
| 50 or 60 Hz notch | p. 14 | `CONFIG_FILTER_50HZ` | `setFilter()`. Refused with `Busy` during continuous conversion, as p. 14 demands. |
| Automatic fault detection | p. 14 | `CONFIG_FAULT_CYCLE_AUTO`, `CONFIG_FAULT_CYCLE_NONE` | `runAutomaticFaultDetection()` |
| Manual fault detection | p. 14 | `CONFIG_FAULT_CYCLE_MANUAL_1`, `CONFIG_FAULT_CYCLE_MANUAL_2` | `runManualFaultDetection()` |
| Clear the fault latch | p. 14 | `CONFIG_FAULT_CLEAR` | `clearFaults()` in `Ready`. During a conversion only as part of `stop()`. |
| Conversion result and fault bit | p. 15 | `REG_RTD_MSB`, `REG_RTD_LSB` | `poll()`, `readSingle()`, `readSample()` |
| Thresholds | p. 16 | `REG_HIGH_FAULT_MSB`, `REG_HIGH_FAULT_LSB`, `REG_LOW_FAULT_MSB`, `REG_LOW_FAULT_LSB` | `setFaultThresholdsRaw()`, `setFaultThresholdsResistance()`, `setFaultThresholdsTemperature()`. A low threshold above the high one is refused, because then every code is a fault. |
| Fault status | p. 16 | `REG_FAULT_STATUS`, `FAULT_HIGH_THRESHOLD`, `FAULT_LOW_THRESHOLD`, `FAULT_REFIN_HIGH`, `FAULT_REFIN_LOW`, `FAULT_RTDIN_LOW`, `FAULT_OVER_UNDER_VOLTAGE` | `readFaultStatus()`, `decodeFaultStatus()` |
| DRDY pin | pp. 8, 19 | | `dataReady()`, `poll()` with the optional pin |
| All settings and the power-on image | pp. 13-16 | | `readConfiguration()`, `dumpRegisters()`, `restoreWritableDefaults()` |
| Other resistors and thermistors | pp. 10-11 | | `codeToResistance()`, `setFaultThresholdsResistance()`. The curve of a thermistor is application code, see the [API overview](api-overview.md). |
| Reset, sleep mode, device ID | pp. 7-18 | | Not possible. The chip has none of them. Bias off saves the current of the RTD. |

## SPI audit

Rev. 3 gives the timing limits on p. 4 and serial protocol on pp. 16–18.

- Address A7 selects write. Reads leave A7 clear. A6:A0 carry the address.
- Bytes are MSB first. Valid timing is mode 1 or mode 3 (CPHA=1).
- Maximum SCLK is 5 MHz.
- The core requests 1 us delays for the 400 ns CS-to-SCLK setup, 100 ns
  final-SCLK-to-CS hold and 400 ns CS-high inactive minima. Actual pin
  timing depends on the transport.
- CS rising triggers a one-shot (p. 13) and starts the specified automatic
  fault-cycle timing interval (p. 3). The core controls CS explicitly.
  When lock callbacks are provided, the core holds the bus lock through
  frame cleanup.

## Conversion and settling audit

Rev. 3 specifies the conversion and automatic-cycle maxima on p. 3.
Note 5 on p. 4 sets the first continuous duration equal to the one-shot
duration. Figure 4 and the D3:D2 description (pp. 12, 14) describe the
manual sequence.

| Behavior | Specification or driver choice |
| --- | --- |
| Bias/input settling | After enabling VBIAS from off, p. 13 requires 10.5 RC plus 1 ms before a one-shot. The driver uses this delay before both conversion modes. |
| One-shot, 60 Hz notch | 55 ms maximum. |
| One-shot, 50 Hz notch | 66 ms maximum. |
| Later continuous period, 60 Hz | 17.6 ms maximum; core rounds conservatively to 18 ms. |
| Later continuous period, 50 Hz | 21 ms maximum. |
| Automatic fault cycle | 600 us maximum. Page 14 recommends manual timing above 100 us RC. The driver enforces that cutoff. |
| Manual step 1 | VBIAS must have settled for at least 5 RC. Figure 4 shows two 100 us delays before FORCE- opens. |
| Manual external settling | Wait at least 5 RC after FORCE- opens. The driver waits 200 us plus 5 RC after step 1. |
| Manual step 2 | The driver waits 200 us for the two illustrated delays, then checks D3:D2 for completion within the operation deadline. |

The 10.5 RC plus 1 ms wait also satisfies the general restart recommendation
of 5 RC plus 1 ms on p. 19. Note 4 on p. 4 gives the reason for the longer
wait at 15-bit resolution.

The manual 200 us waits follow the flowchart. Rev. 3 gives no separate
guaranteed maximum for either manual step. See `runManualFaultDetection()`
and `waitForFaultCycle()` in `src/MAX31865.cpp`.

Wired DRDY is active low. Reading either RTD byte can acknowledge it
(pp. 4, 8). Page 19 describes read completion, but Figure 9 shows DRDY
rising as the address byte ends, before CS returns high. Start paths
flush old RTD data and settings reads avoid both bytes.

The elapsed fallback in `153c3d7` could count a conversion twice.
The corrected driver keeps the 18/21 ms cadence for
overrun estimates and guards fresh reads for 19/22 ms after consumption.
The extra millisecond accounts for clock quantization in software.
See the [functional audit](https://github.com/janhavelka/MAX31865/blob/main/docs/functional-audit-2026-12-25.md).

An active voltage fault halts ADC updates. Updates resume when the condition
ends, while FAULT_STATUS D2 stays latched until cleared (pp. 11, 14, 16).
The driver's D2 check can therefore report a past halt. In continuous
mode without DRDY, the driver freezes its estimate when it observes D2.
If it subsequently reads D2 clear, it starts a full 56/67 ms wait. The
model tests inject that clear reading. The public `clearFaults()` call
requires `Ready`.

## Scaling and CVD audit

The 15-bit code represents `RRTD / RREF = code / 32768` (Tables 4–5 on
p. 15 and the equation on p. 19). The last row of Table 5 prints 0.999
for code 32767. Its exact decoded ratio is 32767/32768. Raw threshold
APIs use the unshifted code and the codec performs the register left shift.

`max31865Iec60751Coefficients()` uses the values printed on p. 10 of Rev. 3,
A=3.9083e-3, B=-5.775e-7, and C=-4.18301e-12.
[IEC 60751:2022, edition 3](https://webstore.iec.ch/en/publication/63753),
[clause 4.2](https://standards.iteh.ai/catalog/standards/sist/9f8d6d0e-7670-47db-a6de-211d516528a4/sist-en-iec-60751-2022)
gives C=-4.183e-12. For a PT100 at -200 degrees C the difference between
the published formulas is 0.0000024 ohm, less than 0.0002 ADC code with
400 ohm RREF. The calculation does not establish sensor or system accuracy.

The default conversion domain is -200 to +850 degrees C. Forward
conversion uses the negative-temperature C term below zero; inverse conversion
uses fixed-count bisection over a validated monotonic domain.

The driver validates RREF against the recommended 350 ohm to 10 kohm range
(p. 2). It accepts custom positive RTD R0 values. The maximum resistance
on the validated curve may equal `RREF * 32767 / 32768`. Only values above
that bound fail the full-scale check.

## Fault and diagnostic audit

Fresh automatic/manual fault detection issues a clear command before
starting. A persistent voltage fault can immediately reassert D2 (p. 14).
Cleanup attempts to restore and verify the desired normally-off/idle-bias
state. Failed cleanup puts the driver in `Fault`. A raw CONFIG write cannot
inject transient command bits or enable automatic conversion. Typed
operations own their timing.

`restoreWritableDefaults()` restores the defined writable fields and
requests a latch clear. The high threshold encodes as FFFEh, equivalent
to the FFFFh power-on threshold because D0 is undefined (Tables 1, 6).
The chip has power-on reset (p. 3) but no documented RESET pin or
software reset command (pp. 7–8, 13–18).

`probe()` only reads registers and preserves counters and last-operation
status. A mismatch or loss of CS control can still put the driver in `Fault`.
The communication test writes the low threshold LSB and attempts to
restore the byte and verify the desired image. `dumpRegisters()` can
acknowledge the DRDY pin. It requires `Ready` or `Fault` and returns `Busy`
during managed acquisition.

Pages 11 and 16 include equality at both thresholds. Page 21 repeats
the inclusive high comparison. Figure 4 and Tables 10–12 (pp. 12, 22–23)
use strict comparisons. The native test `thresholdsFaultLatchAndClearCommand`
checks both equality cases against the model's inclusive comparisons.
Verify both edges on the target device as part of the hardware matrix.

For 3-/4-wire hardware, a broken RTDIN+ lead can float ADC+ and produce an
unpredictable reading that does not reliably trip a threshold. The data sheet
recommends 10 Mohm from RTDIN+ to BIAS to force a full-scale indication
(p. 21). This mitigation needs board-level validation.
