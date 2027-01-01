#!/usr/bin/env python3
"""Check the five focused examples and the diagnostic console.

The console itself is tested by tools/run_native_cli_tests.py and its copied part
by tools/testkit/check_copy.py.
"""

from __future__ import annotations

import configparser
import pathlib
import re


ROOT = pathlib.Path(__file__).resolve().parents[1]
COMMON = ROOT / "examples" / "common"
CLI = ROOT / "examples" / "06_diagnostic_cli"
OLD_PATHS = (
    ROOT / "examples" / "01_basic_bringup_cli",
    ROOT / "examples" / "02_api_smoke",
)

EXAMPLE_REQUIREMENTS = {
    "01_basic_bringup": (
        "rtd.begin(config)",
        "rtd.probe(info)",
        "rtd.readConfiguration(",
    ),
    "02_continuous_sampling": (
        "rtd.startContinuous(",
        "rtd.poll(sample)",
        "MAX31865Error::NoData",
    ),
    "03_one_shot": ("rtd.readOneShot(",),
    "04_fault_diagnostics": (
        "rtd.setFaultThresholdsTemperature(",
        "rtd.runManualFaultDetection(",
        "rtd.runAutomaticFaultDetection(",
    ),
    "05_rtd_configuration": (
        "max31865Iec60751Coefficients()",
        "rtd.temperatureToResistance(",
        "rtd.temperatureToCode(",
        "rtd.readOneShot(",
    ),
}

CLI_FILES = (
    CLI / "main.cpp",
    CLI / "README.md",
    COMMON / "Max31865Console.cpp",
    COMMON / "Max31865Console.h",
    COMMON / "testkit" / "testkit_console.cpp",
    COMMON / "testkit" / "testkit_console.h",
    COMMON / "testkit" / "testkit_port.h",
)

MAIN_REQUIREMENTS = (
    "MAX31865ArduinoBackend",
    "SPI.begin(",
    "max31865ArduinoBackendBind(",
    "max31865ArduinoConfigureControlPins(",
    "config.initialDeviceConfig.wireMode = board::WIRE_MODE",
    "config.initialDeviceConfig.filter = board::FILTER",
    "console.start(config, wired)",
    "console.poll()",
)

FORBIDDEN = (
    r"\bString\b",
    r"\bstd::(?:string|vector|deque|list|map|unordered_map|function)\b",
    r"\bnew\s+[A-Za-z_:]",
    r"\bdelete\b",
    r"\b(?:malloc|calloc|realloc|free)\s*\(",
    r"\b(?:xTaskCreate|vTask|QueueHandle_t|SemaphoreHandle_t|portMUX_TYPE)\b",
    r"\battachInterrupt\s*\(",
)
FORBIDDEN_INCLUDE = re.compile(r"#\s*include\s*[<\"](?:freertos|src)/")
# On the ESP32-S2 it stays false while RTS is off, and a board without a monitor must start too.
SERIAL_WAIT = re.compile(r"!\s*Serial\b")
CPP_COMMENT_OR_LITERAL = re.compile(
    r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
    re.DOTALL,
)


def fail(message: str) -> None:
    raise SystemExit(f"CLI contract FAILED: {message}")


def require_file(path: pathlib.Path) -> None:
    if not path.is_file():
        fail(f"required file is missing: {path.relative_to(ROOT).as_posix()}")


def one_cpp(directory: pathlib.Path) -> pathlib.Path:
    candidates = sorted(directory.rglob("*.cpp"))
    if len(candidates) != 1:
        fail(
            f"expected one translation unit in {directory.relative_to(ROOT).as_posix()}, "
            f"found {len(candidates)}"
        )
    return candidates[0]


def check_forbidden(path: pathlib.Path, text: str) -> None:
    code = CPP_COMMENT_OR_LITERAL.sub('""', text)
    for pattern in (*FORBIDDEN, SERIAL_WAIT.pattern):
        if re.search(pattern, code):
            fail(f"forbidden pattern {pattern!r} in {path.relative_to(ROOT).as_posix()}")
    if FORBIDDEN_INCLUDE.search(text):
        fail(f"forbidden include in {path.relative_to(ROOT).as_posix()}")


def public_functions() -> set[str]:
    """Names of all public functions of the driver class."""
    header = (ROOT / "include" / "MAX31865" / "MAX31865.h").read_text(encoding="utf-8")
    body = CPP_COMMENT_OR_LITERAL.sub("", header)
    body = body[re.search(r"^class MAX31865\b[^;{]*\{", body, re.MULTILINE).end():]
    public = body[body.index("public:") : body.index("private:")]
    return set(re.findall(r"\b([a-z]\w*)\s*\(", public))


def check_monitor_settings() -> None:
    """RTS and DTR select reset and boot mode, only the USB port of the ESP32-S2 needs DTR."""
    config = configparser.ConfigParser(interpolation=None)
    config.read(ROOT / "platformio.ini", encoding="utf-8")
    found = {
        (section, key): config.get(section, key)
        for section in config.sections()
        for key in ("monitor_rts", "monitor_dtr")
        if config.has_option(section, key)
    }
    if found != {
        ("env", "monitor_rts"): "0",
        ("env", "monitor_dtr"): "0",
        ("example_s2", "monitor_dtr"): "1",
    }:
        fail(f"serial monitor lines differ from the board contract: {found}")


def main() -> int:
    require_file(COMMON / "BoardConfig.h")
    require_file(COMMON / "ExampleStatus.h")
    board_config = (COMMON / "BoardConfig.h").read_text(
        encoding="utf-8", errors="strict"
    )
    for token in ("MAX31865WireMode WIRE_MODE", "MAX31865Filter FILTER"):
        if token not in board_config:
            fail(f"BoardConfig.h is missing explicit {token}")
    for old_path in OLD_PATHS:
        if old_path.is_file() or (
            old_path.is_dir() and any(old_path.rglob("*"))
        ):
            fail(f"legacy example remains: {old_path.relative_to(ROOT).as_posix()}")

    for name, requirements in EXAMPLE_REQUIREMENTS.items():
        path = one_cpp(ROOT / "examples" / name)
        text = path.read_text(encoding="utf-8", errors="strict")
        check_forbidden(path, text)
        for token in requirements:
            if token not in text:
                fail(f"{path.relative_to(ROOT).as_posix()} is missing {token}")
        for token in (
            "config.initialDeviceConfig.wireMode = board::WIRE_MODE",
            "config.initialDeviceConfig.filter = board::FILTER",
        ):
            if token not in text:
                fail(f"{path.relative_to(ROOT).as_posix()} is missing {token}")

    for path in CLI_FILES:
        require_file(path)
    main_cpp = CLI_FILES[0]
    console_cpp = COMMON / "Max31865Console.cpp"
    for path in (main_cpp, console_cpp, console_cpp.with_suffix(".h"), *COMMON.glob("*.h")):
        check_forbidden(path, path.read_text(encoding="utf-8", errors="strict"))
    if one_cpp(CLI) != main_cpp:
        fail("the diagnostic example has another main program")
    text = main_cpp.read_text(encoding="utf-8", errors="strict")
    for token in MAIN_REQUIREMENTS:
        if token not in text:
            fail(f"the diagnostic main program is missing {token}")

    # The table itself is checked by its static_assert and by the native console test.
    console = CPP_COMMENT_OR_LITERAL.sub("", console_cpp.read_text(encoding="utf-8", errors="strict"))
    functions = public_functions()
    if len(functions) < 45:
        fail(f"only {len(functions)} public functions found in MAX31865.h")
    for name in sorted(functions):
        if not re.search(rf"(?:chip\(\)\.|driver\.|MAX31865::){name}\b", console):
            fail(f"no command of the diagnostic console uses the public function {name}()")
    check_monitor_settings()

    print("CLI contract PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
