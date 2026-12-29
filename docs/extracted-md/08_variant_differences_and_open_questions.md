# Variant Differences and Open Questions

## Ordering Information

`+` denotes a lead(Pb)-free/RoHS-compliant package. `T` denotes tape and reel. `*EP` denotes exposed pad. [Source: MAX31865 RTD-to-Digital Converter, p. 25]

| Part | Temperature range | Pin-package | Notes | Source |
|---|---|---|---|---|
| MAX31865AAP+ | -40degC to +125degC | 20 SSOP | Lead(Pb)-free/RoHS-compliant package. | [Source: MAX31865 RTD-to-Digital Converter, p. 25] |
| MAX31865AAP+T | -40degC to +125degC | 20 SSOP | Lead(Pb)-free/RoHS-compliant package; tape and reel. | [Source: MAX31865 RTD-to-Digital Converter, p. 25] |
| MAX31865ATP+ | -40degC to +125degC | 20 TQFN-EP | Lead(Pb)-free/RoHS-compliant package; exposed pad. | [Source: MAX31865 RTD-to-Digital Converter, p. 25] |
| MAX31865ATP+T | -40degC to +125degC | 20 TQFN-EP | Lead(Pb)-free/RoHS-compliant package; tape and reel; exposed pad. | [Source: MAX31865 RTD-to-Digital Converter, p. 25] |

## Package Information

For latest package outline information and land patterns, the datasheet directs readers to Maxim's packages page and notes that `+`, `#`, or `-` in the package code indicates RoHS status only; package drawings may show a different suffix character, but the drawing pertains to the package regardless of RoHS status. [Source: MAX31865 RTD-to-Digital Converter, p. 25]

| Package type | Package code | Outline no. | Land pattern no. | Source |
|---|---|---|---|---|
| 20 TQFN-EP | T2055+5 | 21-0140 | 90-0010 | [Source: MAX31865 RTD-to-Digital Converter, p. 25] |
| 20 SSOP | A20+1 | 21-0056 | 90-0094 | [Source: MAX31865 RTD-to-Digital Converter, p. 25] |

## Package/Variant Functional Differences Found

The PDFs identify package and shipping differences, but do not document different register maps, electrical behavior, protocol behavior, ADC behavior, or fault behavior among the listed part numbers. [Source: MAX31865 RTD-to-Digital Converter, p. 13; MAX31865 RTD-to-Digital Converter, p. 14; MAX31865 RTD-to-Digital Converter, p. 15; MAX31865 RTD-to-Digital Converter, p. 16; MAX31865 RTD-to-Digital Converter, p. 17; MAX31865 RTD-to-Digital Converter, p. 25]

The TQFN package has an exposed pad that must connect to GND1; the pin-description table states the exposed pad applies to the TQFN package only. [Source: MAX31865 RTD-to-Digital Converter, p. 8]

Pin numbers differ between TQFN and SSOP, as documented in the pin-description table and pin-configuration figure. [Source: MAX31865 RTD-to-Digital Converter, p. 7; MAX31865 RTD-to-Digital Converter, p. 8]

## Revision History

| Revision number | Revision date | Description | Pages changed | Source |
|---:|---|---|---|---|
| 0 | 10/12 | Initial release | - | [Source: MAX31865 RTD-to-Digital Converter, p. 26] |
| 1 | 1/15 | Revised Benefits and Features section | 1 | [Source: MAX31865 RTD-to-Digital Converter, p. 26] |
| 2 | 5/15 | Added the SSOP package to the datasheet and updated input voltage protection as +/-45 V. | 1, 2, 7, 10, 11, 24 | [Source: MAX31865 RTD-to-Digital Converter, p. 26] |
| 3 | 7/15 | Updated Table 6 | 16 | [Source: MAX31865 RTD-to-Digital Converter, p. 26] |

## Cross-Document Conflicts and Ambiguities

The 2026-12-29 review checked each observation against the [source set](00_document_inventory.md).
Page numbers refer to the MAX31865 Rev. 3 data sheet unless another title is given.

| Topic | Disposition | Evidence and consequence |
|---|---|---|
| Threshold equality | Unresolved on silicon | Pages 11 and 16 include equality on both thresholds. Page 21 also includes it for high. Figure 4 (p. 12) and Tables 10-12 (pp. 22-23) use strict comparisons. Check both edges on hardware. |
| VBIAS settling | Compatible minima | The one-shot wait after enabling bias is at least 10.5 RC + 1 ms (p. 13, also Note 4 on p. 4 for 15-bit settling). This satisfies the general 5 RC + 1 ms recommendation after bias enable or faults (p. 19). |
| DRDY returning high | Timing correction | Page 4 gives 50 ns **typical** from decoding 01h or 02h. Figure 9 (p. 19) shows the rise at the address-to-data transition. Despite the read-completion wording on p. 19, either byte can acknowledge DRDY (p. 8). Do not rely on DRDY staying low until CS rises. |
| SSOP pin 19 | Label difference | Page 7 labels it GND. The pin table on p. 8 identifies it as analog ground GND1 and specifies connection to GND2. The pin number agrees. |
| Platinum RTD alpha | Inconsistent supplemental prose | Design Solution 67 gives 0.00385 and 0.003925 per degree C (pp. 1-2). Its Eq. 1 coefficients agree with p. 10 of Rev. 3. Use the curve for the fitted RTD. |
| Temperature ranges | Different quantities | The RTD curve covers -200 to +850 degrees C (p. 10 and Design Solution 67, pp. 3-4). The converter's ambient operating range is -40 to +125 degrees C (pp. 2, 25). |
| IO-Link index 261 | Module-specific | The MAXREFDES42 quick start (pp. 15-16) divides the packed word by two. SPI registers 01h/02h likewise put the code in bits 15:1 and the fault flag in bit 0 (Table 4, p. 15). Extract the code once. |
| Note 8 units | Preserve printed wording | Page 4 prints 10 ms in a measurement note. The SCLK rise/fall row specifies a 200 ns maximum under Note 9. There is no basis to substitute another unit in Note 8 or to relax the SCLK limit. |

## Facts Not Documented in the PDFs

The rows below delimit what the source set establishes about the bare device.
An undocumented capability alone provides no evidence of a driver defect.

| Missing or weakly specified item | What the PDFs do provide | Source references |
|---|---|---|
| Device ID or silicon revision register | The register map lists only Configuration, RTD data, threshold, and Fault Status registers. | [Source: MAX31865 RTD-to-Digital Converter, p. 13] |
| Software reset command | No software reset command is defined in the serial interface or register sections. | [Sources: MAX31865 RTD-to-Digital Converter, p. 13; MAX31865 RTD-to-Digital Converter, p. 14; MAX31865 RTD-to-Digital Converter, p. 15; MAX31865 RTD-to-Digital Converter, p. 16; MAX31865 RTD-to-Digital Converter, p. 17; MAX31865 RTD-to-Digital Converter, p. 18] |
| Hardware reset pin | No hardware reset pin is present in pin configurations or pin-description table. | [Source: MAX31865 RTD-to-Digital Converter, p. 7; MAX31865 RTD-to-Digital Converter, p. 8] |
| General reserved-bit write policy | The PDFs mark some bits as `X` or don't care but do not provide a general rule to write reserved bits as 0, preserve them, or ignore readback values. | [Source: MAX31865 RTD-to-Digital Converter, p. 14; MAX31865 RTD-to-Digital Converter, p. 16] |
| CRC/checksum/parity | The SPI transaction section describes address and data bytes only; no CRC, checksum, or parity is documented. | [Source: MAX31865 RTD-to-Digital Converter, p. 17; MAX31865 RTD-to-Digital Converter, p. 18] |
| Sample history | One RTD register pair exposes a result. No additional FIFO or sample history is documented. | MAX31865, Table 1, p. 13 and Figure 9, p. 19 |
| Interrupt mask/enable register | DRDY and fault status are documented, but no interrupt mask or interrupt-enable register is listed. | [Sources: MAX31865 RTD-to-Digital Converter, p. 8; MAX31865 RTD-to-Digital Converter, p. 13; MAX31865 RTD-to-Digital Converter, p. 19] |
| Dedicated ADC busy bit | CONFIG D5 is a self-clearing one-shot command. D3:D2 report fault-cycle state. The data sheet gives ADC conversion times and DRDY behavior without defining a separate ADC busy bit. | MAX31865, pp. 3, 13-14, 19 |
| Exact RTD data update atomicity during multibyte reads | The datasheet documents DRDY operation and multibyte transfers, but does not explicitly state whether RTD MSB/LSB values are double-buffered or latched atomically during a read. | [Sources: MAX31865 RTD-to-Digital Converter, p. 17; MAX31865 RTD-to-Digital Converter, p. 18; MAX31865 RTD-to-Digital Converter, p. 19] |
| Default DRDY output state immediately after POR and before first conversion | DRDY low-on-new-data and high-after-read behavior is documented, but no explicit POR DRDY state is stated. | [Sources: MAX31865 RTD-to-Digital Converter, p. 8; MAX31865 RTD-to-Digital Converter, p. 19] |
| Application trip temperatures | Page 21 describes how high and low thresholds help detect opens and shorts. The application chooses the actual trip points. | MAX31865, pp. 16, 21 |
| Fault clear completion timing | The Configuration register clear bit self-clears and clears Fault Status D[7:2], but no explicit timing for clear completion is provided. | [Source: MAX31865 RTD-to-Digital Converter, p. 14] |
| Sensor-specific thermistor calibration | The data sheet describes ratiometric measurement. The supplemental tutorial gives the Steinhart-Hart equation and explains that its coefficients depend on the thermistor. | MAX31865, p. 11 and Temperature Sensor Tutorial, p. 8 |
| Maximum external input filter value | The datasheet gives settling-time rules and says manual fault-detection timing should be used if the input-filter time constant exceeds 100 us, but no absolute maximum filter capacitance is specified. | [Sources: MAX31865 RTD-to-Digital Converter, p. 14; MAX31865 RTD-to-Digital Converter, p. 19] |
| Nonvolatile memory or stored calibration | No nonvolatile configuration, EEPROM, trim, or calibration registers are listed. | [Source: MAX31865 RTD-to-Digital Converter, p. 13] |
| Multi-device chip addressing | The SPI interface uses CS for selection and does not document address pins or in-band device addressing. | [Sources: MAX31865 RTD-to-Digital Converter, p. 7; MAX31865 RTD-to-Digital Converter, p. 8; MAX31865 RTD-to-Digital Converter, p. 16; MAX31865 RTD-to-Digital Converter, p. 17; MAX31865 RTD-to-Digital Converter, p. 18] |
| Broadcast addressing | No broadcast mechanism is documented. | [Source: MAX31865 RTD-to-Digital Converter, p. 16; MAX31865 RTD-to-Digital Converter, p. 17; MAX31865 RTD-to-Digital Converter, p. 18] |
| Endianness beyond SPI byte/bit order | The datasheet specifies MSB-first address/data transfers and register ordering but does not define host CPU endianness terminology. | [Sources: MAX31865 RTD-to-Digital Converter, p. 13; MAX31865 RTD-to-Digital Converter, p. 17] |
| NC pin electrical tolerance | The pin-description table says N.C. is `Do Not Connect`; no further electrical behavior is documented. | [Source: MAX31865 RTD-to-Digital Converter, p. 8] |
| Exact behavior when changing most configuration bits during active conversion | The datasheet explicitly says not to change notch frequency in auto conversion mode, but does not provide a general rule for every other configuration bit during active conversion. | [Source: MAX31865 RTD-to-Digital Converter, p. 13; MAX31865 RTD-to-Digital Converter, p. 14] |
| Fault-status D1/D0 semantics | Fault Status D1 and D0 are marked `x`; no status meaning is defined. | [Source: MAX31865 RTD-to-Digital Converter, p. 16] |
| Fault-threshold LSB D0 handling | Threshold-register LSB D0 is marked `X`; no additional write/read behavior is specified. | [Source: MAX31865 RTD-to-Digital Converter, p. 16] |

## Unreadable or Non-Tabulated Source Areas

No relevant PDF pages used for extraction were unreadable after text extraction and visual inspection.

The typical operating-characteristic plots on datasheet page 6 were summarized by title, axes, visible labels, and conditions. Exact curve data points were not digitized because the PDF provides plots rather than tables of numeric points. [Source: MAX31865 RTD-to-Digital Converter, p. 6]

## Self-Audit Notes

All generated Markdown files were written from the PDFs listed in `00_document_inventory.md`. Non-PDF files in `docs/vendor-reference-code/` were not used as factual sources.

Every register, pin, timing value, fault bit, and conversion formula included in this extraction has a page citation. Open issues above are left unresolved where the PDFs do not provide a definitive resolution.
