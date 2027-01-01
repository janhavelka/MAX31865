"""Tests a MAX31865 over the console of examples/06_diagnostic_cli. Usage: python tools/run_max31865_hil.py --help

docs/TESTING.md says how to wire the board and how to write its bench file.
"""
import sys

from testkit import BASE, main, row

COMMANDS = BASE + [
    row("timeout"), row("timeout", "<ms:1..86400000>", "setting"), row("wiring"),
    row("read", cls="clears"), row("start", cls="setting"), row("trigger", cls="setting"), row("ready", cls="read"),
    row("poll", cls="clears"), row("latest", cls="clears"), row("stop", cls="setting"),
    row("init", cls="setting"), row("recover", cls="setting"), row("config", cls="read"), row("settings"), row("timing"),
    row("health"), row("stats reset", cls="setting"), row("offline"), row("offline", "<failures:1..255>", "setting"),
    row("invalidate", cls="setting"), row("end", cls="setting"),
    row("bias", "<on|off>", "setting"), row("wire", "<2|3|4>", "setting"), row("wire", "<2|3|4> <50|60>", "setting"),
    row("filter", "<50|60>", "setting"), row("thresholds raw", "<low:0..32767> <high:0..32767>", "setting"),
    row("thresholds ohm", "<low:0.000..10000.000> <high:0.000..10000.000>", "setting"),
    row("thresholds c", "<low:-273.150..2000.000> <high:-273.150..2000.000>", "setting"),
    row("apply", "<wire:2|3|4> <50|60> <bias:on|off> <low:0..32767> <high:0..32767>", "setting"),
    row("rtd"), row("rtd", "<rref:350.000..10000.000> <r0:0.001..10000.000> <tau_us:0..409000000>", "setting"),
    row("rtd range", "<min_c:-273.150..2000.000> <max_c:-273.150..2000.000>", "setting"), row("cvd", "<a:float> <b:float> <c:float>", "setting"),
    row("convert code", "<0..32767>"), row("convert ohm", "<0.000..10000.000>"), row("convert c", "<-273.150..2000.000>"),
    row("flags", cls="read"), row("fault-clear", cls="clears"), row("fault-auto", cls="setting"), row("fault-manual", cls="setting"),
    row("reg read", "<addr:0..7>", "clears"), row("reg read", "<addr:0..7> <count:1..8>", "clears"), row("reg dump", cls="clears"),
    row("reg write", "<addr:0..7> <value:0..255>", "setting"), row("reg verify", "<addr:0..7> <value:0..255>", "setting"),
    row("reg defaults", cls="setting"),
    row("driver probe", cls="read"), row("driver config", cls="read"), row("driver thresholds", "<raw|ohm|c>", "read"),
    row("stress", "<count:1..100000>", "setting"), row("stream", "<count:1..100000> <pause_ms:0..60000>", "setting"),
    row("selftest", cls="setting"),
]


# ---------------------------------------------------------------- steps and checks that come again
def shows(command, **fields):
    """The command ends well, sends nothing that changes the chip and gives these values."""
    return dict(command=command, expect=dict(fields=fields))


def gives(command, **fields):
    """The same for a command that writes, or takes a result."""
    return dict(command=command, expect=dict(effect="changed", fields=fields))


def sets(command, **after):
    """A write, then all settings are read back."""
    return dict(command=command, expect=dict(effect="changed"), after=after)


def tells(command, **after):
    """The same for a value that only the driver has, so nothing is sent to the chip."""
    return dict(command=command, after=after)


def refuses(command, code):
    return dict(command=command, expect=dict(code=code))


def fault(command, effect, **fields):
    return dict(command=command, expect=dict(code="DeviceFault", effect=effect, fields=fields))


def as_config(*names):
    """These values are the same as those that config has shown."""
    def judge(answer, saved):
        wrong = [name for name in names if answer[name] != saved["config"][name]]
        return f"{wrong} not as in config" if wrong else None
    return judge


def code_in(answer, first):
    """The code in two registers. The lowest bit is no part of it."""
    return str(int(answer[f"value.{first}"][2:] + answer[f"value.{first + 1}"][2:], 16) >> 1)


def thresholds_as_config(answer, saved):
    """reg read 3 4: the high threshold, then the low one."""
    wanted = [saved["config"]["high_code"], saved["config"]["low_code"]]
    return None if [code_in(answer, 0), code_in(answer, 2)] == wanted else f"registers 3 to 6 do not hold {wanted}"


def result_as_read(answer, saved):
    """reg dump: registers 1 and 2 still hold the result that read has shown."""
    wanted = saved["read"]["rtd_code"]
    return None if code_in(answer, 1) == wanted else f"registers 1 and 2 do not hold {wanted}"


MATCH = shows("probe", match="yes")
READ = {**gives("read"), "measured": ["res_mohm", "temp_mc"]}
CONFIG = dict(command="config", save="config")
IDLE = shows("status", state="Ready", health="READY", known="yes")

# ---------------------------------------------------------------- the way back
RAW = "thresholds raw {low_code} {high_code}"
CHIP = dict(read=["config"],
            set=dict(mode=dict(off="stop"), wire="wire {wire}", filter_hz="filter {filter_hz}", bias="bias {bias}", low_code=RAW, high_code=RAW),
            free=["config", "low_mohm", "low_mc", "high_mohm", "high_mc"])      # the same values as byte, in ohm and in C
CHIP_FIELDS = ["wire", "filter_hz", "bias", "low_code", "high_code"]

COMPONENTS = dict(rref_mohm="402500", r0_mohm="100500", tau_us="1500", min_mc="-150000", max_mc="450000",
                  cvd_a_e9="3908000", cvd_b_e12="-580000", cvd_c_e17="0")
COMPONENTS_BACK = ["rtd {rref_mohm:3} {r0_mohm:3} {tau_us}", "rtd range {min_mc:3} {max_mc:3}", "cvd {cvd_a_e9}e-9 {cvd_b_e12}e-12 {cvd_c_e17}e-17"]

# ---------------------------------------------------------------- cases
LOOK = [
    IDLE, shows("wiring"), shows("timeout"), shows("timing"), shows("health"), shows("offline"), shows("rtd"),
    {**CONFIG, "expect": dict(fields=dict(mode="off"))},
    dict(command="settings", judge=as_config(*CHIP_FIELDS, "low_mohm", "high_mohm", "low_mc", "high_mc")),
    {**shows("driver config", one_shot="no", fault_cycle="0"), "judge": as_config("config", "mode", *CHIP_FIELDS, "low_mohm", "high_mohm", "low_mc", "high_mc")},
    shows("driver probe", match="yes", faults="0x00"),
    dict(command="driver thresholds raw", judge=as_config("low_code", "high_code")),
    dict(command="driver thresholds ohm", judge=as_config("low_mohm", "high_mohm")),
    dict(command="reg read 0", judge=lambda answer, saved: None if answer["value"] == saved["config"]["config"] else "register 0 is not as in config"),
    dict(command="reg read 3 4", judge=thresholds_as_config),
    shows("flags", faults="0x00"),
]

CASES = [
    dict(id="look", kind="check", steps=LOOK),
    dict(id="read", kind="check", steps=[{**READ, "save": "read"}, {**gives("reg dump"), "judge": result_as_read}, READ]),
    dict(id="one-shot", kind="check", steps=[
        gives("trigger"), refuses("config", "Busy"), dict(command="ready", until=dict(ready="yes"), tries=100, wait_ms=20),
        {**READ, "command": "poll"}, refuses("poll", "NoData"), {**READ, "command": "latest"}, MATCH]),
    dict(id="continuous", kind="check", steps=[
        gives("start"), shows("status", state="Converting"), READ, READ, refuses("bias on", "Busy"), gives("stop", verified="yes"), IDLE, MATCH]),

    dict(id="bias", kind="write", field="bias", test_values=["on", "off"], during=[MATCH, READ]),
    dict(id="filter", kind="write", field="filter_hz", test_values=["50", "60"], during=[MATCH, READ]),
    # Not between 2 and 4: the chip has one bit for both, so nobody could see that the write did nothing.
    dict(id="wire", kind="write", field="wire", test_values=["3", "4"], during=[MATCH]),
    dict(id="thresholds", kind="check", steps=[
        sets("thresholds raw 2000 30000", low_code="2000", high_code="30000"), sets("thresholds raw 1000 20000", low_code="1000", high_code="20000"), MATCH]),
    dict(id="apply", kind="check", steps=[
        sets("apply 3 50 on 1234 23456", wire="3", filter_hz="50", bias="on", low_code="1234", high_code="23456"), MATCH,
        sets("wire 2 60", wire="2", filter_hz="60"),
        sets("apply 4 50 off 0 32000", wire="4", filter_hz="50", bias="off", low_code="0", high_code="32000"), MATCH]),
    dict(id="registers", kind="check", steps=[
        sets("apply 3 50 on 1000 20000", wire="3", filter_hz="50", bias="on", low_code="1000", high_code="20000"),
        sets("reg write 6 0xd2", low_code="1001"), {**sets("reg verify 6 0xd4", low_code="1002"), "expect": dict(effect="changed", fields=dict(value="0xd4"))},
        sets("reg write 0 0x01", wire="4", bias="off"), MATCH,
        sets("reg defaults", filter_hz="60", low_code="0", high_code="32767"), MATCH]),

    # Values that only the driver has. The numbers are known here, so the calculation is compared too. Nothing is measured.
    dict(id="components", kind="check", state=["rtd"], restore=COMPONENTS_BACK + [RAW], steps=[
        tells("rtd 402.5 100.5 1500", rref_mohm="402500", r0_mohm="100500", tau_us="1500"),
        tells("rtd range -150 450", min_mc="-150000", max_mc="450000"),
        tells("cvd 3.908e-3 -5.8e-7 0", cvd_a_e9="3908000", cvd_b_e12="-580000", cvd_c_e17="0"),
        refuses("fault-auto", "UnsupportedCommand"),            # the driver refuses it for an RC above 100 us
        tells("rtd 400 100 100", rref_mohm="400000", r0_mohm="100000", tau_us="100"),
        tells("rtd range -200 850", min_mc="-200000", max_mc="850000"),
        tells("cvd 3.9083e-3 -5.775e-7 -4.18301e-12", cvd_a_e9="3908300", cvd_b_e12="-577500", cvd_c_e17="-418301"),
        shows("convert code 8192", ratio_e6="250000", res_mohm="100000", temp_mc="0"),
        shows("convert ohm 138.506", rtd_code="11346", temp_mc=[99990, 100010]),
        shows("convert c 100", rtd_code="11346", res_mohm=[138504, 138507]),
        sets("thresholds ohm 80 140.5", low_code="6554", high_code="11510"),
        shows("driver thresholds ohm", low_mohm=[79990, 80010], high_mohm=[140490, 140510]),
        sets("thresholds c -40 125", low_code="6903", high_code="12120"),
        shows("driver thresholds c", low_mc=[-40050, -39950], high_mc=[124950, 125050]), MATCH]),
    dict(id="offline", kind="check", state=["offline"], set=dict(offline_after="offline {offline_after}"), steps=[
        tells("offline 7", offline_after="7"), tells("offline 8", offline_after="8")]),
    # With an input filter of 10 ms the driver waits 106 ms for VBIAS.
    dict(id="timeout", kind="check", state=["rtd", "timeout"], restore=[*COMPONENTS_BACK, "timeout {timeout_ms}"], steps=[
        tells("rtd 400 100 10000", rref_mohm="400000", r0_mohm="100000", tau_us="10000"), tells("timeout 20", timeout_ms="20"),
        {**sets("start"), "expect": dict(code="OperationTimeout", effect="changed")},
        tells("timeout 2000", timeout_ms="2000"), gives("start"), gives("stop", verified="yes"), IDLE]),
    dict(id="new start", kind="check", state=["rtd", "offline"], own=[*CHIP_FIELDS, *COMPONENTS, "offline_after"],
         restore=["init", *COMPONENTS_BACK, "offline {offline_after}", "apply {wire} {filter_hz} {bias} {low_code} {high_code}"], steps=[
        gives("init", verified="yes"), dict(command="config", save="start"),
        gives("apply 3 50 on 1234 23456", verified="yes"), dict(command="offline 7"), dict(command="end"),
        shows("status", state="Uninitialized"), refuses("probe", "NotInitialized"),
        gives("init", verified="yes"), dict(command="config", same="start"), MATCH, IDLE]),
    dict(id="recover", kind="check", steps=[
        dict(command="invalidate"), shows("status", state="Fault", known="no"), refuses("read", "InvalidState"),
        gives("recover", verified="yes"), IDLE, MATCH]),
    dict(id="counters", kind="check", steps=[
        dict(command="stats reset"), shows("health", good_calls="0", failed_calls="0", frames="0"),
        READ, shows("health", frames="1", good_frames="1", failed_calls="0")]),

    # The chip compares each result with its thresholds, so these two faults need nobody at the wires.
    dict(id="limits", kind="check", restore=[RAW, "fault-clear"], steps=[
        sets("thresholds raw 0 1", low_code="0", high_code="1"), fault("read", "changed", faults="0x80"), fault("flags", "none", high="yes", low="no"),
        sets("thresholds raw 32766 32767", low_code="32766", high_code="32767"), gives("fault-clear", high="no"),
        fault("read", "changed", faults="0x40"), fault("flags", "none", high="no", low="yes"),
        sets("thresholds raw 0 32767", low_code="0", high_code="32767"), gives("fault-clear", faults="0x00"), READ]),
    dict(id="fault check", kind="check", steps=[gives("fault-manual", faults="0x00", verified="yes"), READ, MATCH]),

    dict(id="refused", kind="check", steps=[
        refuses("nonsense", "UNKNOWN_COMMAND"), refuses("wire 5", "BAD_ARGUMENT"), refuses("thresholds raw 0 32768", "BAD_ARGUMENT"),
        refuses("thresholds raw 2000 1000", "InvalidArgument"), refuses("reg write 1 0", "UnsupportedCommand"),
        {**refuses("reg write 0 0xa0", "UnsupportedCommand"), "after": {}}]),
    dict(id="during a job", kind="check", state=["timeout"], steps=[
        dict(command="stream 20 50", job="steps", limit_ms=60000), shows("status", job="stream"),
        refuses("timeout 1", "BUSY"), refuses("filter 50", "BUSY"), refuses("filter 60", "BUSY"),
        dict(command=None, limit_ms=60000, expect=dict(effect="changed", fields=dict(ok="20", failed="0", restored="yes"))), {**MATCH, "after": {}}]),
    dict(id="cancel", kind="check", steps=[
        dict(command="stream 1000 100", job=True, cancel_ms=700, limit_ms=1200000, expect=dict(code="CANCELLED", effect="changed", fields=dict(restored="yes"))),
        IDLE, MATCH]),
    dict(id="selftest", kind="test", command="selftest", limit_ms=30000),
    dict(id="stress", kind="soak", command="stress {samples}", samples=200, sample_ms=500, measured=["temp_mc"],
         expect=dict(effect="changed", fields=dict(restored="yes"))),
    dict(id="stream", kind="soak", command="stream {samples} 200", samples=50, sample_ms=500, measured=["res_mohm", "temp_mc"],
         expect=dict(effect="changed", fields=dict(restored="yes"))),
    dict(id="end", kind="check", steps=[IDLE, MATCH, shows("flags", faults="0x00"), READ]),
]

FAST_RC = ("fault-auto with a result", "only for an input filter RC up to 100 us, see --plan fast-rc")
NOT_TESTED = [
    ("command color <on|off>", "only the text for people"),
    ("open or short sensor", "a person must change the wires, see docs/HARDWARE_BRINGUP.md"),
    ("restart of the converter", "needs a switch in its supply, no command causes it"),
    ("restart of the board", "needs a person at the reset button"),
]
PLAN = dict(library="MAX31865", chip="MAX31865", start_writes="config,thresholds", commands=COMMANDS, config=CHIP, cases=CASES,
            not_restorable=["counters of the driver, stats reset clears them"], not_tested=[*NOT_TESTED, FAST_RC])
AUTO = dict(id="automatic fault check", kind="check", steps=[gives("fault-auto", faults="0x00", verified="yes"), READ, MATCH])

if __name__ == "__main__":
    sys.exit(main({"normal": PLAN, "fast-rc": {**PLAN, "cases": [*CASES, AUTO], "not_tested": NOT_TESTED}}, __file__))
