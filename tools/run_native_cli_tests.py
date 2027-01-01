#!/usr/bin/env python3
"""Run the shipped diagnostic console with the native chip model.

It also compares the stored transcript of all commands, compares the command
list in README.md with the table of the console, and lets the console check
every command line of the documents. These are the lines that start with "> "
in a code block marked as console. --update writes transcript and list again.
"""

from __future__ import annotations

import pathlib
import re
import subprocess
import sys

from native_compile import DRIVER_MODEL_SOURCES, ROOT, build_and_run


TRANSCRIPT = ROOT / "test" / "console_transcript.txt"
README = ROOT / "README.md"
LIST = re.compile(r"(<!-- commands: .*? -->\n```text\n)(.*?)(```\n)", re.DOTALL)
CONSOLE_BLOCK = re.compile(r"^```console\n(.*?)^```", re.DOTALL | re.MULTILINE)
DOCUMENTS = ("README.md", "CHANGELOG.md", "docs/*.md", "examples/**/README.md")


def console(program: pathlib.Path, mode: str, lines: str = "") -> tuple[int, str]:
    result = subprocess.run(
        [str(program), mode], input=lines, encoding="utf-8", stdout=subprocess.PIPE, check=False
    )
    return result.returncode, result.stdout


def compare(path: pathlib.Path, wanted: str, update: bool) -> None:
    if update:
        path.write_text(wanted, encoding="utf-8", newline="\n")
    elif path.read_text(encoding="utf-8") != wanted:
        raise SystemExit(
            f"{path.name} differs from the console, see tools/run_native_cli_tests.py --update"
        )


def document_lines() -> list[str]:
    lines = []
    for pattern in DOCUMENTS:
        for path in sorted(ROOT.glob(pattern)):
            for block in CONSOLE_BLOCK.findall(path.read_text(encoding="utf-8")):
                lines += [line[2:] for line in block.splitlines() if line.startswith("> ")]
    return lines


def main() -> int:
    update = sys.argv[1:] == ["--update"]
    program = build_and_run(
        "native_cli_tests",
        (
            *DRIVER_MODEL_SOURCES,
            "examples/common/testkit/testkit_console.cpp",
            "examples/common/Max31865Console.cpp",
            "test/console_tests.cpp",
        ),
        include_dirs=("include", "test", "examples"),
    )
    compare(TRANSCRIPT, console(program, "transcript")[1], update)

    commands = console(program, "commands")[1]
    readme = README.read_text(encoding="utf-8")
    if len(LIST.findall(readme)) != 1:
        raise SystemExit("README.md has no list of the commands")
    compare(README, LIST.sub(lambda part: part[1] + commands + part[3], readme), update)

    lines = document_lines()
    code, unknown = console(program, "accept", "".join(line + "\n" for line in lines))
    if code or not lines:
        raise SystemExit(f"the console does not know these lines of the documents:\n{unknown}")
    print(f"transcript, command list and {len(lines)} lines of the documents agree with the console")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
