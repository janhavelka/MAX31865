#!/usr/bin/env python3
"""Test the plan of run_max31865_hil.py on this PC, without a board.

The shipped console with the chip model runs as a program. The complete plan
must end with PASS and leave chip and driver as they were. Then each of FAULTS
is built into a copy of one source file, and no run may end with PASS. At last
the run is stopped after each of EVENTS, and the runner must put all back.
"""

from __future__ import annotations

import concurrent.futures
import itertools
import json
import os
import pathlib
import shutil
import subprocess
import sys

from native_compile import DRIVER_MODEL_SOURCES, ROOT, STRICT_CXX_FLAGS, find_compiler


BUILD = ROOT / ".pio" / "native_hil_tests"
CONSOLE = "examples/common/Max31865Console.cpp"
MODEL = "test/support/Max31865DeviceModel.cpp"
PROGRAM = "test/console_program.cpp"
SOURCES = (*DRIVER_MODEL_SOURCES, "examples/common/testkit/testkit_console.cpp", CONSOLE, PROGRAM)
INCLUDES = ("-Iinclude", "-Isrc", "-Itest", "-Iexamples", "-Iexamples/common")
RUNNER = "tools/run_max31865_hil.py"
OPTIONS = ["--bench", "docs/hil/bench.example.json", "--framework", "arduino", "--full",
           "--expect-commit", "0123456789abcdef0123456789abcdef01234567"]  # of the program
PARALLEL = 4

AFTER_FIVE_SAMPLES = "        app.poll();\n        if (static bool done = false; !done && app.driver.health().sampleFrameSuccessCount == 5U) {\n            done = true;\n"
# {name: (file, old text, new text, a case that must find it)}
FAULTS = {
    # chip
    "another resistance": (PROGRAM, "enqueueSample(8990U)", "enqueueSample(12000U)", "read"),
    "chip compares no threshold": (MODEL, "if (code >= high)", "if (code > high && high == 0U)", "limits"),
    "conversion changes a threshold": (MODEL, "    setReadySample(code, faults);\n    _conv", "    _registers[max31865_cmd::REG_LOW_FAULT_LSB] ^= 0x10U;\n    setReadySample(code, faults);\n    _conv", "one-shot"),
    "chip restarts": (PROGRAM, "        app.poll();\n", AFTER_FIVE_SAMPLES + "            scripted.device().powerOnReset();\n            (void)scripted.device().enqueueSample(8990U);\n        }\n", "continuous"),
    # board
    "board restarts": (PROGRAM, "        app.poll();\n", AFTER_FIVE_SAMPLES + "            app.start(config, MAX31865Status::Ok());\n        }\n", "continuous"),
    "board goes away": (PROGRAM, "        app.poll();\n", AFTER_FIVE_SAMPLES + "            std::_Exit(0);\n        }\n", "continuous"),
    # console: commands that say more than they do
    "answer of read comes after 6 s": (CONSOLE, "Result read(Call &c)\n{\n", "Result read(Call &c)\n{\n    for (const uint32_t start = app->board.port.now(); app->board.port.now() - start < 6000U;) {}\n", "read"),
    "bias writes nothing": (CONSOLE, "return written(c, chip().setBias(c.isOn(0), limit()));", "c.effect(Effect::Changed); return written(c, Status::Ok());", "bias"),
    "wire 2 becomes 4": (CONSOLE, "WIRES[] = {MAX31865WireMode::TwoWire", "WIRES[] = {MAX31865WireMode::FourWire", "apply"),
    "high threshold gets lost": (CONSOLE, "setFaultThresholdsRaw(codes(c, 0), limit())", "setFaultThresholdsRaw({codes(c, 0).lowCode, 32767U}, limit())", "thresholds"),
    "stop does not stop": (CONSOLE, "Result stop(Call &c) { return compared(c, chip().stop(limit())); }", "Result stop(Call &c)\n{\n    c.effect(Effect::Changed);\n    c.verified(true);\n    return {};\n}", "continuous"),
    "fault-clear only reads": (CONSOLE, "    const Result r = answer(chip().clearFaults(limit()));\n", "    c.effect(Effect::Changed);\n    const Result r;\n", "limits"),
    "timeout is ignored": (CONSOLE, "    app->timeoutMs = static_cast<uint32_t>(c.integer(0));\n", "    (void)c;\n", "timeout"),
    "end forgets nothing": (CONSOLE, "Result end(Call &)\n{\n    chip().end();\n", "Result end(Call &)\n{\n", "new start"),
    "wrong temperature for a code": (CONSOLE, "showOhms(c, s, ohms);\n    s = chip().resistanceToTemperature(ohms, celsius);", "showOhms(c, s, ohms);\n    s = chip().resistanceToTemperature(ohms * 1.01F, celsius);", "components"),
    "result without a temperature": (CONSOLE, '        c.value("temp_mc", steps(sample.temperatureC), named("temperature", 3, "C"));\n', "", "read"),
    # console: tests
    "stress makes one sample less": (CONSOLE, "    for (uint32_t i = 0U; i < count && goOn(c) &&", "    for (uint32_t i = 1U; i < count && goOn(c) &&", "stress"),
    "cancel does not end the job": (CONSOLE, "    work();\n    return go;", "    work();\n    return go || true;", "cancel"),
    "test ends without stop": (CONSOLE, "    const Result after = compareSettings();\n    c.restored(after.ok());", "    if (r.ok()) {\n        (void)chip().startContinuous(limit());\n    }\n    const Result after;\n    c.restored(true);", "during a job"),
}
# After the answer to this command somebody types Ctrl+C, or the port is lost and the board goes on. The last two: the
# runner is killed while the chip measures, and the next run gets this option.
EVENTS = (*itertools.product(("ctrl_c", "port_lost"), ("trigger", "start", "invalidate", "end")), ("restore-from", "start"), ("release", "start"))


def run(command: list[str], **more) -> subprocess.CompletedProcess[str]:
    return subprocess.run(command, cwd=ROOT, encoding="utf-8", errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False, **more)


def compile_file(source: str | pathlib.Path, target: pathlib.Path, *flags: str) -> pathlib.Path:
    done = run([find_compiler(), *(flags or STRICT_CXX_FLAGS), *INCLUDES, "-c", str(source), "-o", str(target)])
    if done.returncode:
        raise SystemExit(f"{source} does not compile\n{done.stdout}")
    return target


def link(objects: list[pathlib.Path], name: str) -> pathlib.Path:
    program = BUILD / (name.replace(" ", "_") + ".exe")
    done = run([find_compiler(), *STRICT_CXX_FLAGS, *map(str, objects), "-pthread", "-o", str(program)])
    if done.returncode:
        raise SystemExit(f"{name} does not link\n{done.stdout}")
    return program


def run_python(folder: pathlib.Path, *command: str) -> subprocess.CompletedProcess[str]:
    shutil.rmtree(folder, ignore_errors=True)  # a run that ended badly keeps its claim on the board there
    folder.mkdir()
    home = {"HOME": str(folder), "USERPROFILE": str(folder)}  # the runner notes there who uses a board
    return run([sys.executable, *command], env={**os.environ, **home}, stdin=subprocess.DEVNULL)


def last_result(folder: pathlib.Path) -> dict:
    results = sorted(folder.glob("*/result.json"), key=os.path.getmtime)
    return json.loads(results[-1].read_text(encoding="utf-8")) if results else {}


def lines_of(settings: pathlib.Path) -> list[str]:
    return settings.read_text(encoding="utf-8").splitlines() if settings.exists() else []


def test_run(program: pathlib.Path, plan: str, start: str, *options: str) -> tuple[int, dict, list[str], str]:
    """Exit code, result file, the settings of the chip after each change and the output of the runner."""
    folder = BUILD / f"{program.stem}_{plan}_{start or 'usual'}"
    settings = folder / "settings.txt"
    done = run_python(folder, RUNNER, *OPTIONS, "--plan", plan, "--out", str(folder), *options, "--program", str(program), str(settings), start)
    return done.returncode, last_result(folder), lines_of(settings), done.stdout


def good_run(program: pathlib.Path, plan: str, start: str, *options: str) -> None:
    code, result, settings, output = test_run(program, plan, start, *options)
    silent = [point["name"] for point in result.get("not_tested", []) if point["reason"] == "not sent"]
    if (code, result.get("verdict"), result["restore"]["result"] if result else None) != (0, "PASS", "equal"):
        raise SystemExit(f"plan {plan}, start {start or 'usual'}: no PASS\n{output}")
    if len(set(settings)) < 20 or settings[0] != settings[-1]:
        raise SystemExit(f"plan {plan}, start {start or 'usual'}: the settings were\n{settings[0]}\nand are now\n{settings[-1]}")
    if silent != ["command color <on|off>"]:
        raise SystemExit(f"plan {plan}: nobody says why these are not sent: {silent}")
    print(f"plan {plan}, start {start or 'usual'}: PASS, {len(settings)} settings, the last one is the first one", flush=True)


def fault_run(name: str, objects: dict[str, pathlib.Path]) -> str | None:
    """What is wrong with the runner, None if it found the fault."""
    file, old, new, case = FAULTS[name]
    text = (ROOT / file).read_text(encoding="utf-8")
    if text.count(old) != 1:
        return f"{name}: its text stands {text.count(old)} times in {file}"
    source = BUILD / (name.replace(" ", "_") + ".cpp")
    source.write_text(text.replace(old, new), encoding="utf-8")
    broken = compile_file(source, source.with_suffix(".o"), "-std=c++17", "-w")
    program = link([broken if known == file else built for known, built in objects.items()], name)
    code, result, _, output = test_run(program, "normal", "other", "--soak-cycles", "10")
    cases = {book["id"]: book["result"] for book in result.get("cases", [])}
    found = code in (1, 3) and result["exit_code"] == code and cases[case] in ("FAIL", "INCONCLUSIVE")
    print(f"{name}: {result.get('verdict')} {result.get('causes')}, case {case}: {cases.get(case)}", flush=True)
    return None if found else f"{name}: exit code {code}\n{output}"


def restart_run(program: pathlib.Path, start: str) -> None:
    """A short dip of the supply fails only the case in which it comes. The settings must be back."""
    _, result, settings, output = test_run(program, "normal", start, "--soak-cycles", "10")
    bad = [book["id"] for book in result.get("cases", []) if book["result"] not in ("PASS", "NOT_RUN")]
    if bad != ["continuous"] or settings[0] != settings[-1]:
        raise SystemExit(f"chip restarts, start {start or 'usual'}: {bad}, the settings are\n{settings[-1]}\n{output}")


def event_run(program: pathlib.Path, event: str, command: str) -> str | None:
    folder = BUILD / f"{event}_{command}"
    done = run_python(folder, __file__, event, command, str(program), str(folder))
    print(f"{event} after {command}: {'all put back' if done.returncode == 0 else 'FAILED'}", flush=True)
    return None if done.returncode == 0 else f"{event} after {command}\n{done.stdout}"


def run_with_event(event: str, command: str, program: str, folder: str) -> int:
    """In an own process: the case with this command and the event after its answer, then the next run on the same board."""
    from run_max31865_hil import PLAN
    from testkit import cli, ports

    class Board(ports.ProgramPort):
        """The program goes on when the port is closed or lost."""

        board, is_sent, is_over = None, False, False

        def open(self) -> bool:
            if self.board is None and super().open():
                self.board = self.link
            self.link, self.lost = self.board, False
            return True

        def close(self) -> None:
            self.link = None

        def write(self, line: str) -> None:
            self.is_sent = f" {command} *" in line
            super().write(line)

        def _next(self) -> str:
            text = super()._next()
            if self.is_sent and " type=done " in text and not self.is_over:
                self.is_over = True
                if event == "ctrl_c":
                    self.interrupts.count += 1
                elif event == "port_lost":
                    self.link, self.lost = None, True
                else:
                    raise SystemExit  # nothing in the runner catches this
            return text

    boards: list[Board] = []

    def same_board(*how) -> Board:
        if not boards:
            boards.append(Board(*how))
        _, boards[0].person, boards[0].interrupts, boards[0].note = how
        return boards[0]

    def start(*options: str) -> int:
        return cli.main({"normal": {**PLAN, "cases": cases}}, str(ROOT / RUNNER), [*OPTIONS, "--out", folder, *options, "--program", program, str(settings)])

    cli.ProgramPort = same_board
    settings = pathlib.Path(folder) / "settings.txt"
    cases = [next(case for case in PLAN["cases"] if any(step["command"] == command for step in case.get("steps", []))), PLAN["cases"][-1]]
    try:
        first = start()
    except SystemExit:
        first = None
    result, lines = last_result(pathlib.Path(folder)), lines_of(settings)
    run = {"restore-from": str(pathlib.Path(folder) / result["run_id"]), "release": result["run_id"]}.get(event)
    is_right = first is None if run else first in (1, 3) and lines[0] == lines[-1]
    second = start(*([f"--{event}", run] if run else []))
    is_back = lines[0] == lines_of(settings)[-1]
    boards[0].board.close()
    print(f"after the event {lines[-1]}\nexit codes {first} and {second}, settings back: {is_back}")
    return 0 if is_right and is_back and second == 0 else 1


def main() -> int:
    if len(sys.argv) > 1:
        return run_with_event(*sys.argv[1:])
    BUILD.mkdir(parents=True, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(PARALLEL) as pool:
        built = pool.map(lambda file: compile_file(file, BUILD / (pathlib.Path(file).stem + ".o")), SOURCES)
        objects = dict(zip(SOURCES, built))
        good = link(list(objects.values()), "good")
        first = pool.submit(good_run, good, "normal", "")
        second = pool.submit(good_run, good, "fast-rc", "other", "--soak-cycles", "10")
        wrong = [text for text in pool.map(lambda name: fault_run(name, objects), FAULTS) if text]
        wrong += [text for text in pool.map(lambda event: event_run(good, *event), EVENTS) if text]
        first.result()
        second.result()
    for start in ("", "other"):
        restart_run(BUILD / "chip_restarts.exe", start)
    if wrong:
        raise SystemExit("wrong:\n" + "\n".join(wrong))
    print(f"{len(FAULTS)} faults in chip, board and console, none ends with PASS, and {len(EVENTS)} stopped runs that put all back")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
