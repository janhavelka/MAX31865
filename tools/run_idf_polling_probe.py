#!/usr/bin/env python3
"""Reproduce the Prompt 01 stop condition using the tagged ESP-IDF HAL."""

import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from native_compile import build_and_run


REVISION = "8c19b156084a0753687347cca1f5355782893533"
HAL = "components/esp_hal_gpspi"


def sdk_source(sdk: Path, path: str) -> str:
    return subprocess.check_output(
        ["git", "-C", str(sdk), "show", f"{REVISION}:{HAL}/{path}"],
        encoding="utf-8",
    )


def function(source: str, signature: str) -> str:
    start = source.index(signature)
    end = source.index("\n}", start) + 2
    return source[start:end] + "\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path, help="ESP-IDF Git checkout containing v6.0.1")
    sdk = parser.parse_args().sdk
    # Include just the real register operations and their caller. The probe
    # supplies the register model in place of the target's memory-mapped I/O.
    hal_start = function(sdk_source(sdk, "spi_hal_iram.c"), "void spi_hal_user_start(")
    for target in ("s2", "s3"):
        ll = sdk_source(sdk, f"esp32{target}/include/hal/spi_ll.h")
        apply_config = function(ll, "static inline void spi_ll_apply_config(")
        user_start = function(ll, "static inline void spi_ll_user_start(")
        with TemporaryDirectory(prefix="max31865-spi-hal-") as directory:
            header = Path(directory) / "sdk_spi_start.h"
            header.write_text(apply_config + user_start + hal_start, encoding="utf-8")
            build_and_run(
                f"idf_polling_probe_{target}",
                ("test/idf_polling_probe.cpp",),
                include_dirs=("test", directory),
                definitions=(f"CONFIG_IDF_TARGET_ESP32{target.upper()}=1",),
            )


if __name__ == "__main__":
    main()
