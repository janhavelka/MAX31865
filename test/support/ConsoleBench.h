#pragma once

#include <stdio.h>
#include <string.h>

#include <functional>
#include <string>

#include "common/Max31865Console.h"
#include "support/ScriptedMax31865Transport.h"

namespace max31865_test {

/** Port of the console. Its clock is the one of the chip model, so conversions end while the console sleeps. */
class ModelPort final : public testkit::Port {
public:
    explicit ModelPort(ScriptedMax31865Transport &scripted) : _scripted(scripted)
    {
        framework = "pc";
        frameworkVersion = "1";
        target = "host";
        (void)memcpy(board, "0a1b2c", sizeof(board));
    }

    int read() override
    {
        const uint32_t ms = now();
        longestGapMs = ms - _lastReadMs > longestGapMs ? ms - _lastReadMs : longestGapMs;
        _lastReadMs = ms;
        // The event log of the model is short, and only the first events of a line are of interest.
        if (_scripted.eventCount() > TRANSPORT_EVENT_CAPACITY / 2U) {
            _scripted.resetLog();
        }
        if (rx.empty() && whenQuiet) {
            whenQuiet();
        }
        if (rx.empty()) {
            return NONE;
        }
        const int c = static_cast<unsigned char>(rx[0]);
        rx.erase(0, 1);
        return c;
    }
    size_t write(const char *data, size_t size) override
    {
        out.append(data, size);
        return size;
    }
    uint32_t now() override { return static_cast<uint32_t>(_scripted.timeUs() / 1000U); }
    void sleep() override { _scripted.advanceTimeMs(1U); }
    uint32_t random() override { return 0x5C1F09AEU; }

    std::string rx;
    std::string out;
    std::function<void()> whenQuiet; ///< Called when the console wants input and there is none.
    uint32_t longestGapMs = 0U;      ///< Longest time in which the console did not look for input.

private:
    ScriptedMax31865Transport &_scripted;
    uint32_t _lastReadMs = 0U;
};

/** The shipped console with driver, chip model and port. */
struct ConsoleBench {
    ScriptedMax31865Transport scripted;
    ModelPort port{scripted};
    Max31865Console app;
    std::string startText;

    explicit ConsoleBench(
        bool hasDrdy = true,
        const std::function<void(ConsoleBench &)> &beforeStart = nullptr,
        const MAX31865Status &wired = MAX31865Status::Ok())
        : app({port,
               "0123456789abcdef0123456789abcdef01234567",
               "yes",
               {12, 13, 11, 10, hasDrdy ? 9 : MAX31865_PIN_UNUSED},
               1000000U})
    {
        MAX31865BeginConfig config = max31865DefaultBeginConfig();
        config.transport = scripted.makeTransport(hasDrdy, false, true);
        config.defaultOperationTimeoutMs = 250U;
        config.rtd.inputFilterTimeConstantUs = 1000U;
        (void)chip().enqueueSample(8192U);
        if (beforeStart) {
            beforeStart(*this);
        }
        app.start(config, wired);
        startText = untilPrompt();
        (void)say("color off");
    }

    Max31865DeviceModel &chip() { return scripted.device(); }

    /** Types a line, runs it and gives all output. */
    std::string say(const std::string &line)
    {
        port.out.clear();
        port.rx = line + "\n";
        return untilPrompt();
    }
    /** The same line from a program, which gets records. */
    std::string ask(const std::string &line)
    {
        const std::string body = "@" + std::to_string(++_requests) + " 5c1f09ae " + line;
        char sum[12];
        (void)snprintf(sum, sizeof(sum), " *%08x", static_cast<unsigned>(testkit::crc32(0U, body)));
        const std::string end = " req=" + std::to_string(_requests) + " type=done ";
        port.out.clear();
        port.rx = body + sum + "\n";
        do {
            app.poll();
        } while (port.out.find('\n', port.out.find(end)) == std::string::npos);
        return port.out;
    }
    /** The same, and types `later` when the console asks for input for the given time, counted from 0. */
    std::string sayDuring(const std::string &line, uint32_t time, const std::string &later)
    {
        uint32_t asked = 0U;
        port.whenQuiet = [&] {
            if (asked++ == time) {
                port.rx = later + "\n";
            }
        };
        const std::string text = say(line);
        port.whenQuiet = nullptr;
        return text;
    }

    /** All that the driver can set, as the chip holds it. */
    std::string settings()
    {
        // Without the command bits, which clear themselves.
        std::string bytes(1U, static_cast<char>(chip().registerValue(0U) & max31865_cmd::CONFIG_PERSISTENT_MASK));
        for (uint8_t address = 3U; address < 7U; ++address) {
            bytes += static_cast<char>(chip().registerValue(address));
        }
        return bytes;
    }
    /** No conversion and no current through the sensor. */
    bool isIdle() { return !chip().conversionRunning() && (chip().registerValue(0U) & 0xE0U) == 0U; }

private:
    std::string untilPrompt()
    {
        size_t seen = 0U;
        do {
            seen = port.out.size();
            app.poll();
        } while (port.out.size() != seen || seen < 2U || port.out.compare(seen - 2U, 2U, "> ") != 0);
        return port.out;
    }

    uint32_t _requests = 0U;
};

inline bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

} // namespace max31865_test
