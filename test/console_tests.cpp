#include "support/ConsoleBench.h"
#include "support/TestHarness.h"

#include <stdio.h>
#include <string.h>

#include <iostream>
#include <string>
#include <vector>

// The shipped console with the driver and the chip model. The rules of the console itself (lines, records, output,
// limits) are tested in the repository that it is copied from, tools/testkit/check_copy.py keeps the copy equal.

using namespace max31865_test;

namespace {

// Each row of the table once, in an order in which all of them end well. The transcript shows what they say.
const char *const SCRIPT[] = {
    "help", "help measure", "help thresholds", "version", "color off", "status", "cancel", "timeout", "timeout 200", "wiring",
    "read", "result", "trigger", "ready", "read", "start", "status", "read", "latest", "stop", "probe", "config", "settings", "timing",
    "bias on", "wire 3", "wire 4 50", "filter 60", "thresholds raw 0 32766", "thresholds ohm 80 140.5", "thresholds c -40 125",
    "driver thresholds raw", "driver thresholds ohm", "driver thresholds c", "rtd", "rtd 430 100 100", "rtd range -100 400", "cvd 3.9083e-3 -5.775e-7 -4.18301e-12", "settings",
    "convert code 8192", "convert ohm 100", "convert c 25.5", "flags", "fault-clear", "fault-auto", "fault-manual",
    "reg read 0", "reg read 1 2", "reg dump", "reg write 6 0x40", "reg verify 5 0x20", "driver probe", "driver config",
    "apply 2 60 off 1 32000", "config", "selftest", "stress 101",
    "stream 2 30", "health", "stats reset", "offline 3", "offline", "recover", "reg defaults", "invalidate", "init", "start", "stop", "end", "init"};
/** Needs a result that is ready, so it is not in the script. */
const char *const POLL = "poll";

std::string plain(std::string text)
{
    for (size_t at = 0U; (at = text.find('\r', at)) != std::string::npos;) {
        text.erase(at, 1U);
    }
    return text;
}

size_t count(const std::string &text, const std::string &part)
{
    size_t n = 0U;
    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) {
        ++n;
    }
    return n;
}
/** Every command has one end, and only an end names the effect. */
size_t ends(const std::string &text) { return count(text, ", effect="); }

/** Name of the row that takes this line, and its class. */
const testkit::Row *rowOf(const std::string &line)
{
    size_t rows = 0U;
    const testkit::Row *const table = Max31865Console::table(rows);
    for (size_t i = 0U; i < rows; ++i) {
        const std::string name = table[i].name;
        const bool isHelp = table[i].builtin == testkit::Row::Builtin::Help;
        if (line.compare(0U, name.size(), name) == 0 && (line.size() == name.size() || line[name.size()] == ' ') &&
            (isHelp || testkit::detail::firstWrong(table[i], std::string_view(line).substr(name.size())) == 0)) {
            return &table[i];
        }
    }
    return nullptr;
}

std::string transcript()
{
    ConsoleBench bench(false);
    std::string text = plain(bench.startText);
    for (const char *const line : SCRIPT) {
        text += line + ("\n" + plain(bench.say(line)));
    }
    return text.substr(0U, text.size() - 2U); // without the last prompt
}

bool everyRowRunsAndEndsWell()
{
    ConsoleBench bench(false);
    std::vector<const testkit::Row *> seen{rowOf(POLL)};
    for (const char *const line : SCRIPT) {
        const std::string text = bench.say(line);
        const testkit::Row *const row = rowOf(line);
        if (row == nullptr || !has(text, "[I] " + std::string(row->name) + ": OK (0)") || ends(text) != 1U) {
            fprintf(stderr, "%s\n%s\n", line, text.c_str());
            return false;
        }
        seen.push_back(row);
    }
    CHECK(bench.port.longestGapMs <= 100U);
    bench.say("trigger");
    bench.scripted.advanceTimeMs(100U);
    CHECK(has(bench.say(POLL), "  temperature: 0.000 C"));

    size_t rows = 0U;
    const testkit::Row *const table = Max31865Console::table(rows);
    for (size_t i = 0U; i < rows; ++i) {
        bool found = false;
        for (const testkit::Row *const row : seen) {
            found = found || row == &table[i];
        }
        if (!found) {
            fprintf(stderr, "no line for: %s %s\n", table[i].name, table[i].args);
            return false;
        }
    }
    return true;
}

/** The values of an answer as text for people or as records, all in the form of a record. */
std::vector<std::string> values(const std::string &text, bool isRecord)
{
    std::vector<std::string> found;
    if (isRecord) {
        for (size_t at = text.find(" type=row "); at != std::string::npos; at = text.find(" type=row ", at + 1U)) {
            std::string row = text.substr(at + 1U, text.find(" *", at) - at);
            for (size_t key = row.find('=', row.find(" index=") + 7U); key != std::string::npos; key = row.find('=', key + 1U)) {
                found.push_back(row.substr(key + 1U, row.find(' ', key) - key - 1U));
            }
        }
        return found;
    }
    for (size_t at = text.find("\n  "); at != std::string::npos; at = text.find("\n  ", at + 1U)) {
        const size_t begin = text.find(": ", at) + 2U;
        if (begin > text.find('\n', at + 1U)) {
            continue; // a line only for people
        }
        std::string value = text.substr(begin, text.find_first_of(" \n", begin) - begin);
        const size_t point = value.find('.');
        if (point != std::string::npos) {
            value.erase(point, 1U);
            const size_t first = value[0] == '-' ? 1U : 0U;
            const size_t digit = value.find_first_not_of('0', first);
            value.erase(first, (digit == std::string::npos ? value.size() - 1U : digit) - first);
        }
        found.push_back(value);
    }
    return found;
}

bool aProgramGetsTheSameValues()
{
    std::vector<std::string> texts;
    {
        ConsoleBench person(false);
        for (const char *const line : SCRIPT) {
            texts.push_back(plain(person.say(line)));
        }
    }
    ConsoleBench program(false);
    for (size_t i = 0U; i < texts.size(); ++i) {
        const std::string line = SCRIPT[i];
        const std::string records = plain(program.ask(line));
        CHECK(has(records, " type=done ") && has(records, " code=OK "));
        // Help, version, result and rows for many samples come from the shared part and look different on purpose.
        if (line.compare(0U, 4U, "help") == 0 || line == "version" || line == "result" || line == "stress 101") {
            continue;
        }
        std::vector<std::string> forPeople = values("\n" + texts[i], false);
        std::vector<std::string> forProgram = values(records, true);
        if (line == "health") { // its last three values are times
            CHECK(forPeople.size() == 24U && forProgram.size() == 24U);
            forPeople.resize(21U);
            forProgram.resize(21U);
        }
        if (forPeople != forProgram) {
            fprintf(stderr, "%s\n%s%s", line.c_str(), texts[i].c_str(), records.c_str());
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------- effect and compared settings

bool effectSaysWhatTheFramesDid()
{
    ConsoleBench bench;
    CHECK(has(bench.say("reg read 0"), "OK (0), detail=0, effect=none"));
    CHECK(has(bench.say("reg read 7"), "OK (0), detail=0, effect=none"));
    CHECK(has(bench.say("reg read 0 2"), "OK (0), detail=0, effect=changed")); // DRDY goes high
    CHECK(has(bench.say("timeout 250"), "OK (0), detail=0, effect=none"));
    CHECK(has(bench.say("reg write 1 0"), "effect=none"));
    CHECK(has(bench.say("filter 50"), "effect=changed, verified=yes"));
    CHECK(has(bench.say("start"), "effect=changed, verified=no"));
    CHECK(has(bench.say("filter 60"), "[E] filter: Busy (4), detail=0, effect=none"));
    CHECK(has(bench.say("stop"), "effect=changed, verified=yes"));

    bench.scripted.resetLog();
    CHECK(bench.scripted.addFailure(makeFailure(EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
    const std::string text = bench.say("wire 3");
    CHECK(has(text, "[E] wire: SpiTransferFailed") && has(text, "effect=unknown, verified=no"));
    return true;
}

/** Each line with each of its frames failing once, both if the chip took the frame and if not. */
bool eachFailedFrameIsToldAndTestsPutTheSettingsBack()
{
    struct Case {
        const char *first;
        const char *line;
    };
    static const Case CASES[] = {
        {"", "read"}, {"", "start"}, {"", "trigger"}, {"start", "stop"}, {"trigger", "stop"}, {"start", "read"}, {"", "init"}, {"", "recover"},
        {"", "bias on"}, {"", "wire 3"}, {"", "wire 3 50"}, {"", "filter 50"}, {"", "thresholds raw 100 200"}, {"", "thresholds ohm 80 140"},
        {"", "thresholds c -40 125"}, {"", "apply 3 50 on 5 6"}, {"", "fault-clear"}, {"rtd 400 100 100", "fault-auto"}, {"", "fault-manual"},
        {"", "reg write 6 0x40"}, {"", "reg verify 6 0x40"}, {"filter 50", "reg defaults"}, {"", "selftest"}, {"", "stress 2"}, {"", "stream 2 5"}};
    static const EventKind KINDS[] = {EventKind::Transfer, EventKind::ChipSelectAssert, EventKind::ChipSelectDeassert};

    size_t failures = 0U;
    for (const Case &test : CASES) {
        const std::string name = rowOf(test.line)->name;
        const bool isTest = std::string(rowOf(test.line)->group) == "tests";
        for (const EventKind kind : KINDS) {
            for (const FailureEffect effect : {FailureEffect::NotApplied, FailureEffect::Applied}) {
                for (uint32_t n = 1U; n < 100U; ++n) {
                    ConsoleBench bench;
                    // Settings that differ from the power-on values and from those of the cases.
                    CHECK(has(bench.say("thresholds raw 300 20000"), "verified=yes"));
                    if (test.first[0] != '\0') {
                        CHECK(has(bench.say(test.first), ": OK (0)"));
                    }
                    const std::string before = bench.settings();
                    bench.scripted.resetLog();
                    CHECK(bench.scripted.addFailure(makeFailure(kind, n, MAX31865Error::SpiTransferFailed, effect)));
                    const std::string text = bench.say(test.line);
                    if (bench.scripted.matchingEventCount(kind) < n) {
                        CHECK(has(text, "[I] " + name + ": OK (0)"));
                        break;
                    }
                    ++failures;
                    bench.scripted.clearFailures();
                    const bool changed = bench.settings() != before;
                    const std::string probe = bench.say("probe");
                    const bool good = ends(text) == 1U && has(text, "[E] " + name + ": ") && !(changed && has(text, "effect=none")) &&
                        !(has(text, "verified=yes") && !has(probe, "  match: yes")) &&
                        // One bad frame must not leave a test with other settings. If it was the last comparison, nobody knows.
                        !(isTest && (changed || !bench.isIdle()));
                    if (!good || !has(bench.say("recover"), "effect=changed, verified=yes") || !has(bench.say("read"), ": OK (0)")) {
                        fprintf(stderr, "%s, event kind %u, number %u\n%s%s", test.line, static_cast<unsigned>(kind), n, text.c_str(), probe.c_str());
                        return false;
                    }
                }
            }
        }
    }
    CHECK(failures > 200U);
    return true;
}

/** Each written frame arrives once with a wrong bit, and the SPI reports nothing. */
bool aWrongBitInAWriteIsNotCalledVerified()
{
    static MAX31865Transport real;
    static uint32_t writes;
    static uint32_t bad;
    for (const char *const line : {"init", "recover", "reg defaults", "stop", "bias on", "wire 3 50", "filter 50", "thresholds raw 100 200", "apply 3 50 on 5 6", "reg write 0 1"}) {
        for (bad = 1U;; ++bad) {
            ConsoleBench bench(false);
            if (std::string(line) == "stop") {
                CHECK(has(bench.say("start"), ": OK (0)"));
            }
            real = bench.app.config.transport;
            writes = 0U;
            bench.app.config.transport.transfer = [](void *user, const uint8_t *tx, uint8_t *rx, size_t length, uint32_t timeoutMs) {
                uint8_t sent[max31865_cmd::NUM_REGISTERS + 1U];
                (void)memcpy(sent, tx, length);
                const bool isBad = (tx[0] & max31865_cmd::WRITE_BIT) != 0U && ++writes == bad;
                sent[1] = static_cast<uint8_t>(sent[1] ^ (isBad ? 0x01U : 0x00U));
                return real.transfer(user, sent, rx, length, timeoutMs);
            };
            const std::string text = bench.say(line);
            const std::string probe = bench.say("probe");
            if (has(text, "verified=yes") && !has(probe, "  match: yes")) {
                fprintf(stderr, "%s, written frame %u\n%s%s", line, static_cast<unsigned>(bad), text.c_str(), probe.c_str());
                return false;
            }
            if (writes < bad) {
                CHECK(has(text, "verified=yes") && bad > 1U);
                break;
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------- jobs

bool aStopAtAnyTimePutsTheSettingsBack()
{
    for (const char *const line : {"stress 3", "stream 3 20"}) {
        const std::string name = rowOf(line)->name;
        uint32_t stops = 0U;
        for (uint32_t time = 0U; time < 1000U; ++time) {
            ConsoleBench bench(time % 2U == 0U);
            CHECK(has(bench.say("filter 50"), "verified=yes"));
            const std::string before = bench.settings();
            const std::string text = bench.sayDuring(line, time, "cancel");
            if (has(text, "stopped=none") || !has(text, "cancel: ")) {
                break; // the job was over
            }
            ++stops;
            CHECK(has(text, "[I] cancel: OK (0), detail=0, effect=none, stopped=" + name));
            CHECK(has(text, "[E] " + name + ": CANCELLED (-)"));
            CHECK(ends(text) == 2U);
            CHECK(!has(text, "effect=changed") || has(text, "restored=yes"));
            CHECK(bench.settings() == before && bench.isIdle());
            CHECK(has(bench.say("status"), "  state: Ready"));
        }
        CHECK(stops >= 3U);
    }
    return true;
}

bool commandsDuringAJob()
{
    ConsoleBench bench(false);
    CHECK(has(bench.sayDuring("stream 3 20", 5U, "status"), "  job: stream"));
    const std::string text = bench.sayDuring("stress 3", 1U, "timeout 1");
    CHECK(has(text, "[E] timeout: BUSY (-)") && has(text, "[I] stress: OK (0)"));
    CHECK(has(bench.say("timeout"), "timeout_ms: 250"));
    // The limit holds the whole job, but no more than a day. In 32 bits the second one would be 79 s.
    CHECK(has(bench.sayDuring("stream 100 60000", 9U, "cancel"), "limit_ms=6030000,"));
    CHECK(has(bench.sayDuring("stream 71287 60000", 9U, "cancel"), "limit_ms=86400000,"));
    return true;
}

/** A program sends it to end the measuring, and does not know what was before. */
bool recoverComesBackFromEveryState()
{
    for (const char *const line : {"read", "start", "trigger", "invalidate", "end"}) {
        ConsoleBench bench;
        const std::string before = bench.settings();
        CHECK(has(bench.say(line), ": OK (0)"));
        CHECK(has(bench.say("recover"), "[I] recover: OK (0), detail=0, effect=changed, verified=yes"));
        CHECK(has(bench.say("status"), "  state: Ready") && bench.settings() == before && bench.isIdle());
    }
    ConsoleBench bench;
    const std::string text = bench.sayDuring("stream 3 20", 5U, "recover");
    CHECK(has(text, "[E] stream: CANCELLED (-)") && has(text, "[I] recover: OK (0)") && bench.isIdle());
    return true;
}

/** A large input filter needs a second for VBIAS. The console must go on, and a stopped start must not measure. */
bool longDriverWaitsAreJobs()
{
    for (const char *const line : {"start", "trigger", "read", "fault-manual"}) {
        ConsoleBench bench(false);
        CHECK(has(bench.say("rtd 400 100 100000"), "OK (0)"));
        CHECK(has(bench.say(line), "OperationTimeout"));
        CHECK(has(bench.say("recover"), "verified=yes"));
        CHECK(has(bench.say("timeout 5000"), "OK (0)"));
        const std::string text = bench.say(line);
        CHECK(has(text, std::string(line) + ": accepted, limit_ms=15000") && has(text, std::string(line) + ": OK (0)"));
        CHECK(has(bench.say("stop"), "OK (0)") && bench.isIdle());
        CHECK(has(bench.sayDuring(line, 5U, "status"), std::string("  job: ") + line));
        CHECK(has(bench.say("recover"), "verified=yes"));
        CHECK(has(bench.sayDuring(line, 5U, "cancel"), ": CANCELLED (-)"));
        CHECK(bench.isIdle());
        CHECK(has(bench.say("probe"), "  match: yes"));
        CHECK(bench.port.longestGapMs <= 100U);
    }
    return true;
}

// ---------------------------------------------------------------- chip that is gone, stuck or new

bool aMissingChipIsToldAndTheConsoleGoesOn()
{
    for (const uint8_t idle : {uint8_t{0x00U}, uint8_t{0xFFU}}) {
        for (const bool hasDrdy : {false, true}) {
            ConsoleBench bench(hasDrdy, [idle](ConsoleBench &b) { b.chip().disconnectAfterFrames(0U, idle); });
            CHECK(has(bench.startText, "init: \x1b") || has(bench.startText, "init: RegisterVerifyFailed"));
            CHECK(has(bench.say("status"), "  state: Fault"));
            CHECK(has(bench.say("probe"), "[E] probe: ProbeMismatch") || idle == 0x00U);
            for (const char *const line : SCRIPT) {
                const testkit::Row *const row = rowOf(line);
                const std::string text = bench.say(line);
                CHECK(ends(text) == 1U);
                CHECK(!has(text, "verified=yes") && !has(text, "restored=yes"));
                // Only a raw read shows what the bus gives.
                CHECK(!has(text, "effect=changed") || has(text, "[E] ") || std::string(row->group) == "reg");
            }
            CHECK(bench.port.longestGapMs <= 100U);
            bench.chip().reconnect();
            CHECK(has(bench.say("init"), "[I] init: OK (0)"));
            CHECK(has(bench.say("read"), "[I] read: OK (0)"));
        }
    }
    return true;
}

/** The chip goes away at any frame of a test, so nobody can put its settings back. */
bool aChipThatGoesAwayInATestIsNotCalledRestored()
{
    for (const char *const line : {"selftest", "stress 2", "stream 2 5"}) {
        uint32_t frames = 0U;
        for (; frames < 100U; ++frames) {
            ConsoleBench bench(false);
            CHECK(has(bench.say("filter 50"), "verified=yes"));
            const std::string before = bench.settings();
            bench.chip().disconnectAfterFrames(frames, 0x00U);
            const std::string text = bench.say(line);
            if (has(text, ": OK (0)")) {
                break;
            }
            CHECK(ends(text) == 1U && !has(text, "restored=yes"));
            CHECK(!has(text, "effect=changed") || has(text, "restored=no"));
            bench.chip().reconnect();
            CHECK(has(bench.say("recover"), "verified=yes") && bench.settings() == before && bench.isIdle());
            CHECK(has(bench.say("read"), ": OK (0)"));
        }
        CHECK(frames > 5U && frames < 100U);
    }
    return true;
}

bool aRestartOfTheChipIsFoundByProbe()
{
    ConsoleBench bench(false);
    CHECK(has(bench.say("thresholds c -40 125"), "verified=yes"));
    bench.chip().powerOnReset();
    (void)bench.chip().enqueueSample(8192U);
    const std::string before = bench.settings();
    CHECK(has(bench.say("read"), "[I] read: OK (0)")); // the driver does not notice it
    const std::string text = bench.say("probe");
    CHECK(has(text, "  match: no") && has(text, "[E] probe: ProbeMismatch (17)") && has(text, "effect=none"));
    CHECK(has(bench.say("status"), "  state: Ready") && bench.settings() == before);
    CHECK(has(bench.say("stress 2"), "[E] stress: ProbeMismatch (17)"));
    CHECK(has(bench.say("driver probe"), "  match: no\r\n") && has(bench.say("status"), "  state: Fault"));
    CHECK(has(bench.say("probe"), "ProbeMismatch"));
    CHECK(has(bench.say("recover"), "verified=yes") && has(bench.say("probe"), "  match: yes"));

    // In continuous mode the driver compares nothing at the stop.
    CHECK(has(bench.say("start"), "OK (0)"));
    bench.chip().powerOnReset();
    (void)bench.chip().enqueueSample(8192U);
    CHECK(has(bench.say("stop"), "[E] stop: ProbeMismatch") && has(bench.say("recover"), "verified=yes"));

    // During a job.
    uint32_t reads = 0U;
    bench.port.whenQuiet = [&] {
        if (++reads == 10U) {
            bench.chip().powerOnReset();
        }
    };
    const std::string job = bench.say("stream 5 20");
    bench.port.whenQuiet = nullptr;
    CHECK(has(job, "[E] stream: RegisterVerifyFailed") && has(job, "restored=yes") && bench.isIdle());
    CHECK(has(bench.say("probe"), "  match: yes"));
    return true;
}

/** DRDY never goes low, but the chip answers. */
bool aStuckDrdyEndsEachWait()
{
    ConsoleBench bench;
    bench.scripted.resetLog();
    bench.app.config.transport.readPin = [](void *, MAX31865Pin, bool *level) {
        *level = true;
        return MAX31865Status::Ok();
    };
    CHECK(has(bench.say("init"), "OK (0)"));
    CHECK(has(bench.say("read"), "[E] read: DrdyTimeout"));
    CHECK(has(bench.say("status"), "  state: Ready") && bench.isIdle());
    std::string text = bench.say("stress 2");
    CHECK(has(text, "[E] stress: DrdyTimeout") && has(text, "restored=yes, ok=0, failed=2"));
    text = bench.say("stream 2 5");
    CHECK(has(text, "[E] stream: DrdyTimeout") && has(text, "restored=yes, ok=0, failed=2"));
    CHECK(bench.isIdle() && bench.port.longestGapMs <= 100U);
    return true;
}

bool aFaultOfTheSensorShowsItsBits()
{
    ConsoleBench bench(false);
    CHECK(has(bench.say("thresholds c 10 20"), "verified=yes")); // the model gives 0 C
    std::string text = bench.say("read");
    CHECK(has(text, "[E] read: DeviceFault") && has(text, "  code: 8192") && has(text, "  faults: 0x40"));
    text = bench.say("flags");
    CHECK(has(text, "  RTD below the low threshold: yes") && has(text, "[E] flags: DeviceFault") && has(text, "effect=none"));
    CHECK(has(bench.say("status"), "  faults: 0x40"));
    text = bench.say("fault-clear");
    CHECK(has(text, "[I] fault-clear: OK (0)") && has(text, "  RTD below the low threshold: no"));
    bench.chip().setFaultInputs(max31865_cmd::FAULT_REFIN_HIGH);
    text = bench.say("fault-manual");
    CHECK(has(text, "  REFIN- above 0.85 VBIAS: yes") && has(text, "[E] fault-manual: DeviceFault") && has(text, "verified=yes"));
    return true;
}

bool aFailedPinSetupIsTheAnswerOfInit()
{
    ConsoleBench bench(false, nullptr, MAX31865Status::Error(MAX31865Error::GpioFailed, "SPI pins"));
    CHECK(has(bench.startText, "GpioFailed (13), detail=0, effect=none, SPI pins"));
    CHECK(has(bench.say("init"), "[E] init: GpioFailed"));
    CHECK(has(bench.say("recover"), "[E] recover: GpioFailed"));
    CHECK(has(bench.say("probe"), "[E] probe: NotInitialized"));
    CHECK(has(bench.say("status"), "  state: Uninitialized"));
    return true;
}

// ---------------------------------------------------------------- the rest

/** The thresholds in the chip are codes, so another reference resistor gives them another meaning. */
bool newComponentsTellTheNewThresholds()
{
    ConsoleBench bench(false);
    CHECK(has(bench.say("thresholds ohm 80 140"), "verified=yes"));
    const std::string before = bench.settings();
    const std::string text = bench.say("rtd 430 100 1000");
    CHECK(has(text, "  low resistance: 86.005 ohm") && has(text, "  high resistance: 150.503 ohm") && has(text, "effect=none"));
    CHECK(bench.settings() == before);
    CHECK(has(bench.say("rtd range 100 100"), "[E] rtd range: InvalidArgument"));
    CHECK(has(bench.say("settings"), "  RREF: 430.000 ohm"));
    return true;
}

/** Without DRDY only tick() counts the results that nobody took. */
bool theLoopDoesTheRegularWork()
{
    ConsoleBench bench(false);
    CHECK(has(bench.say("start"), "OK (0)"));
    for (uint32_t i = 0U; i < 1000U; ++i) {
        bench.app.poll();
    }
    CHECK(!has(bench.say("health"), "  overruns: 0"));
    return true;
}

/** A line with a zero byte or a tail was run up to that place before. */
bool aDamagedLineRunsNothing()
{
    ConsoleBench bench;
    const std::string before = bench.settings();
    for (const std::string &line : {std::string("filter 50\0 x", 12U), std::string("filter 50 x"), std::string("filter 050 confirm x"), std::string("fil ter 50")}) {
        CHECK(has(bench.say(line), "effect=none"));
        CHECK(bench.settings() == before);
    }
    return true;
}

} // namespace

/**
 * Without an argument: all tests.
 * transcript: what the script says. commands: the list for the README. accept: runs each line of stdin and says which ones
 * the console does not know.
 */
int main(int argc, char **argv)
{
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "transcript") {
        std::cout << transcript();
        return 0;
    }
    if (mode == "commands") {
        ConsoleBench bench;
        const std::string text = plain(bench.say("help"));
        std::cout << text.substr(0U, text.find("[I] help"));
        return 0;
    }
    if (mode == "accept") {
        ConsoleBench bench;
        int wrong = 0;
        for (std::string line; std::getline(std::cin, line);) {
            const std::string text = bench.say(line);
            if (has(text, "UNKNOWN_COMMAND") || has(text, "BAD_ARGUMENT")) {
                std::cout << line << '\n';
                wrong = 1;
            }
        }
        return wrong;
    }
    static const TestCase TESTS[] = {
        {"every row runs and ends well", everyRowRunsAndEndsWell},
        {"a program gets the same values", aProgramGetsTheSameValues},
        {"effect says what the frames did", effectSaysWhatTheFramesDid},
        {"each failed frame is told and tests put the settings back", eachFailedFrameIsToldAndTestsPutTheSettingsBack},
        {"a wrong bit in a write is not called verified", aWrongBitInAWriteIsNotCalledVerified},
        {"a stop at any time puts the settings back", aStopAtAnyTimePutsTheSettingsBack},
        {"commands during a job", commandsDuringAJob},
        {"recover comes back from every state", recoverComesBackFromEveryState},
        {"long driver waits are jobs", longDriverWaitsAreJobs},
        {"a missing chip is told and the console goes on", aMissingChipIsToldAndTheConsoleGoesOn},
        {"a chip that goes away in a test is not called restored", aChipThatGoesAwayInATestIsNotCalledRestored},
        {"a restart of the chip is found by probe", aRestartOfTheChipIsFoundByProbe},
        {"a stuck DRDY ends each wait", aStuckDrdyEndsEachWait},
        {"a fault of the sensor shows its bits", aFaultOfTheSensorShowsItsBits},
        {"a failed pin setup is the answer of init", aFailedPinSetupIsTheAnswerOfInit},
        {"new components tell the new thresholds", newComponentsTellTheNewThresholds},
        {"the loop does the regular work", theLoopDoesTheRegularWork},
        {"a damaged line runs nothing", aDamagedLineRunsNothing}};
    return runTests(TESTS, sizeof(TESTS) / sizeof(TESTS[0]));
}
