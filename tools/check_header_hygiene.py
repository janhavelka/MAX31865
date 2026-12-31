#!/usr/bin/env python3
"""Compile standalone public headers and check their reference tables."""

from __future__ import annotations

import pathlib
import re
import subprocess
import tempfile

from native_compile import STRICT_CXX_FLAGS, find_compiler


ROOT = pathlib.Path(__file__).resolve().parents[1]
NEUTRAL_HEADERS = (
    "MAX31865/MAX31865.h",
    "MAX31865/CommandTable.h",
    "MAX31865/Config.h",
    "MAX31865/Protocol.h",
    "MAX31865/Status.h",
    "MAX31865/Transport.h",
    "MAX31865/Version.h",
)
CORE_SOURCES = (
    "src/MAX31865.cpp",
    "src/MAX31865_Protocol.cpp",
)
GUARDED_HEADERS = ("MAX31865/ArduinoBackend.h",)
# First column of the table in docs/DATASHEET_AUDIT.md. Some rows name no field
# and no call, so nothing else notices if one is lost.
CHIP_FUNCTIONS = (
    "Bias on or off",
    "Continuous conversion",
    "One-shot conversion",
    "Stop a running one-shot",
    "2-, 3- or 4-wire connection",
    "50 or 60 Hz notch",
    "Automatic fault detection",
    "Manual fault detection",
    "Clear the fault latch",
    "Conversion result and fault bit",
    "Thresholds",
    "Fault status",
    "DRDY pin",
    "All settings and the power-on image",
    "Other resistors and thermistors",
    "Reset, sleep mode, device ID",
)


def compile_probe(
    compiler: str,
    source: pathlib.Path,
    output: pathlib.Path,
    *extra: str,
) -> None:
    subprocess.run(
        [
            compiler,
            *STRICT_CXX_FLAGS,
            *extra,
            "-c",
            str(source),
            "-o",
            str(output),
        ],
        cwd=ROOT,
        check=True,
    )


def class_table_calls(header: str) -> list[str]:
    """Return the calls in the first column of the effect table."""
    table = header.split("### What each call does to the chip", 1)[1]
    table = table.split("class MAX31865 final", 1)[0]
    calls: list[str] = []
    for line in table.splitlines():
        cells = [cell.strip() for cell in line.split("|")]
        if len(cells) > 2:
            calls += re.findall(r"(\w+)\(\)", cells[1])
    return calls


def check_reference_tables() -> None:
    """Keep the tables of calls, chip functions and constants complete."""
    header = (ROOT / "include/MAX31865/MAX31865.h").read_text(encoding="utf-8")
    constants = re.findall(
        r"static constexpr \w+ (\w+)\s*=",
        (ROOT / "include/MAX31865/CommandTable.h").read_text(encoding="utf-8"),
    )
    declarations = header.split("class MAX31865 final", 1)[1]
    declarations = declarations.split("private:", 1)[0]
    public = set(re.findall(r"^    [\w ]+ (\w+)\(", declarations, re.M))
    device_calls = set(
        re.findall(r"^    MAX31865Status (\w+)\((?![^;]*\) const;)",
                   declarations, re.M)
    )
    if not device_calls or not constants:
        raise SystemExit("Public calls or constants were not parsed")

    calls = class_table_calls(header)
    if sorted(calls) != sorted(device_calls):
        raise SystemExit(
            "Effect table in MAX31865.h differs from the public calls: "
            f"{sorted(set(calls) ^ device_calls) or 'a call is listed twice'}"
        )

    test = (ROOT / "test/native_protocol_tests.cpp").read_text(encoding="utf-8")
    tested = re.findall(r"^    SHEET\((\w+),", test, re.M)
    if sorted(tested) != sorted(constants):
        raise SystemExit(
            "Constant table in native_protocol_tests.cpp differs from "
            f"CommandTable.h: {sorted(set(tested) ^ set(constants))}"
        )

    audit = (ROOT / "docs/DATASHEET_AUDIT.md").read_text(encoding="utf-8")
    functions = audit.split("## Chip functions and calls", 1)[1]
    functions = functions.split("\n## ", 1)[0]
    unknown = set(re.findall(r"`(\w+)\(\)`", functions)) - public
    fields = {
        name for name in constants
        if re.match(r"(REG|CONFIG|FAULT)_", name)
        and not re.search(r"_(RESET|MASK|LAST)$", name)
    }
    missing = fields - set(re.findall(r"`([A-Z0-9_]+)`", functions))
    rows = re.findall(r"^\| ([^|]+) \|", functions, re.M)[2:]
    if tuple(rows) != CHIP_FUNCTIONS:
        raise SystemExit(
            "Function table in DATASHEET_AUDIT.md: rows differ from "
            f"CHIP_FUNCTIONS: {sorted(set(rows) ^ set(CHIP_FUNCTIONS))}"
        )
    if unknown or missing:
        raise SystemExit(
            "Function table in DATASHEET_AUDIT.md: "
            f"unknown calls {sorted(unknown)}, missing fields {sorted(missing)}"
        )


def main() -> int:
    check_reference_tables()
    compiler = find_compiler()
    for relative in (
        *(f"include/{header}" for header in NEUTRAL_HEADERS),
        *CORE_SOURCES,
    ):
        source = ROOT / relative
        if not source.is_file():
            raise SystemExit(f"Required framework-neutral file is missing: {relative}")
        text = source.read_text(encoding="utf-8", errors="strict")
        for token in ("ARDUINO", "ESP_PLATFORM"):
            if token in text:
                raise SystemExit(
                    f"Framework-neutral API/source must not branch on {token}: "
                    f"{relative}"
                )

    for header in GUARDED_HEADERS:
        if not (ROOT / "include" / header).is_file():
            raise SystemExit(f"Required guarded header is missing: include/{header}")

    with tempfile.TemporaryDirectory(prefix="max31865-header-hygiene-") as name:
        temporary = pathlib.Path(name)
        for esp_platform in (False, True):
            label = "esp-platform" if esp_platform else "neutral"
            definitions = ("-DESP_PLATFORM=1",) if esp_platform else ()
            for index, header in enumerate(NEUTRAL_HEADERS):
                source = temporary / f"{label}-{index}.cpp"
                source.write_text(
                    f'#include "{header}"\nint main() {{ return 0; }}\n',
                    encoding="utf-8",
                    newline="\n",
                )
                compile_probe(
                    compiler,
                    source,
                    temporary / f"{label}-{index}.o",
                    "-Iinclude",
                    "-UARDUINO",
                    *definitions,
                )

            for index, header in enumerate(GUARDED_HEADERS):
                source = temporary / f"{label}-guarded-{index}.cpp"
                source.write_text(
                    f'#include "{header}"\nint main() {{ return 0; }}\n',
                    encoding="utf-8",
                    newline="\n",
                )
                compile_probe(
                    compiler,
                    source,
                    temporary / f"{label}-guarded-{index}.o",
                    "-Iinclude",
                    "-UARDUINO",
                    *definitions,
                )

        for index, source_name in enumerate(CORE_SOURCES):
            compile_probe(
                compiler,
                ROOT / source_name,
                temporary / f"core-esp-platform-{index}.o",
                "-Iinclude",
                "-Isrc",
                "-UARDUINO",
                "-DESP_PLATFORM=1",
            )

        arduino_source = temporary / "arduino-backend.cpp"
        arduino_source.write_text(
            '#include "MAX31865/ArduinoBackend.h"\n'
            "int main() { return 0; }\n",
            encoding="utf-8",
            newline="\n",
        )
        for target in ("CONFIG_IDF_TARGET_ESP32S2", "CONFIG_IDF_TARGET_ESP32S3"):
            compile_probe(
                compiler,
                arduino_source,
                temporary / f"arduino-{target}.o",
                "-Iinclude",
                "-Itest/stubs",
                "-DARDUINO=10800",
                f"-D{target}=1",
            )

    print("Header hygiene check PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
