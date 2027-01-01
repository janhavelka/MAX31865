#include "Max31865Console.h"

#include <math.h>

#include <iterator>

using namespace testkit;

namespace
{
using Status = MAX31865Status;
using State = MAX31865State;

constexpr uint32_t PIECE_MS = 10U; // longest sleep of the driver in one piece
constexpr uint32_t QUIET_MS = 85U; // then the console must read its input again, a normal one-shot is shorter

Max31865Console *app = nullptr;
MAX31865 &chip() { return app->driver; }
uint32_t limit() { return app->timeoutMs; }
uint32_t now() { return app->board.port.now(); }

const char *yesNo(bool yes) { return yes ? "yes" : "no"; }

Result answer(const Status &s)
{
    if (s.ok())
    {
        return {};
    }
    return {max31865ErrorName(s.code), static_cast<int32_t>(s.code), s.detail, s.msg == nullptr ? "" : s.msg};
}

/** The driver has compared all settings when such a call ends well. */
Result written(Call &c, const Status &s)
{
    c.verified(s.ok());
    return answer(s);
}

// ---------------------------------------------------------------- transport, waiting and regular work

/** Tells the console what a frame did. Reading a result also changes the chip: DRDY goes high. */
Status transfer(void *user, const uint8_t *tx, uint8_t *rx, size_t length, uint32_t timeoutMs)
{
    const Status s = app->config.transport.transfer(user, tx, rx, length, timeoutMs);
    bool changes = (tx[0] & max31865_cmd::WRITE_BIT) != 0U;
    for (size_t i = 1U; i < length && !changes; ++i)
    {
        changes = max31865RegisterReadAcknowledgesDrdy(static_cast<uint8_t>(tx[0] + i - 1U));
    }
    // InvalidState: the backend refused, no byte went out.
    const bool untouched = !changes || s.code == MAX31865Error::InvalidState;
    app->console.effect(untouched ? Effect::None : s.ok() ? Effect::Changed : Effect::Unknown);
    return s;
}

/**
 * The driver sleeps inside of its calls. After a long time the command becomes a job and the console reads its input
 * here. Only cached rows can run then, they show what the driver has stored. A stop counts after the call, because the
 * driver has no safe place to leave it.
 */
void sleepMs(void *user, uint32_t ms)
{
    while (ms > 0U)
    {
        const uint32_t piece = ms < PIECE_MS ? ms : PIECE_MS;
        app->config.transport.sleepMs(user, piece);
        ms -= piece;
        if (app->call == nullptr || now() - app->heardMs < QUIET_MS)
        {
            continue;
        }
        if (!app->isJob)
        {
            app->isJob = true;
            app->call->startJob(limit() < DAY_MS / 4U ? 2U * limit() + 5000U : DAY_MS);
        }
        (void)app->call->keepGoing();
        app->heardMs = now();
    }
}

/** For the rows whose driver call can sleep. With -fsanitize=undefined GCC checks the table only if such templates return auto. */
template <Function F>
auto waits(Call &c)
{
    app->call = &c;
    app->isJob = false;
    app->heardMs = now();
    const Result r = F(c);
    app->call = nullptr;
    return r;
}

void work()
{
    const MAX31865Transport &clock = app->config.transport;
    chip().tick(clock.nowMs(clock.user));
}

/** In jobs instead of keepGoing() and pause(). */
bool goOn(Call &c, uint32_t ms = 0U)
{
    const bool go = c.pause(ms);
    work();
    app->heardMs = now();
    return go;
}

/** Each sample can take its full limit. */
void startSamples(Call &c, uint32_t count, uint32_t pauseMs)
{
    const uint64_t ms = static_cast<uint64_t>(count) * (static_cast<uint64_t>(limit()) + pauseMs) + 5000U;
    app->isJob = true;
    c.startSamples(ms > DAY_MS ? DAY_MS : static_cast<uint32_t>(ms));
}

// ---------------------------------------------------------------- settings in the chip

/** All that the driver can set. Not 01h and 02h, because reading them takes the result away. */
struct Settings
{
    uint8_t config = 0U;
    MAX31865FaultThresholds limits{};

    /** As the driver compares: the command bits of CONFIG are no setting. */
    bool operator==(const Settings &other) const
    {
        const int changed = (config ^ other.config) & max31865RegisterVerifyMask(max31865_cmd::REG_CONFIG);
        return changed == 0 && limits.lowCode == other.limits.lowCode && limits.highCode == other.limits.highCode;
    }
};

/** Raw reads. Unlike the typed reads of the driver they never change its state. */
Status readSettings(Settings &out)
{
    uint8_t bytes[4]{};
    Status s = chip().readRegister(max31865_cmd::REG_CONFIG, out.config, limit());
    if (s.ok())
    {
        s = chip().readRegisters(max31865_cmd::REG_HIGH_FAULT_MSB, bytes, sizeof(bytes), limit());
    }
    if (s.ok())
    {
        (void)max31865DecodeThreshold(bytes, out.limits.highCode);
        (void)max31865DecodeThreshold(bytes + 2, out.limits.lowCode);
    }
    return s;
}

/** What the chip holds between conversions with the settings of the driver. */
Settings wantedSettings()
{
    const MAX31865DeviceConfig want = chip().desiredConfiguration();
    Settings s;
    s.config = static_cast<uint8_t>(
        (want.biasEnabled ? max31865_cmd::CONFIG_BIAS : 0U) |
        (want.wireMode == MAX31865WireMode::ThreeWire ? max31865_cmd::CONFIG_3WIRE : 0U) |
        static_cast<uint8_t>(want.filter));
    s.limits = want.thresholds;
    return s;
}

Result different(const Settings &found)
{
    return answer(Status::Error(
        MAX31865Error::ProbeMismatch, "no chip, or it has other settings than the driver (restart?), see recover", found.config));
}

Result compareSettings()
{
    Settings found;
    const Status s = readSettings(found);
    if (!s.ok())
    {
        return answer(s);
    }
    return found == wantedSettings() ? Result{} : different(found);
}

// ---------------------------------------------------------------- values

/** Steps of the last shown place. */
int64_t steps(float value, double perUnit = 1000.0) { return llround(static_cast<double>(value) * perUnit); }

/** A threshold as code, in ohm and in degrees. A code outside of the temperature range has no degrees. */
void showLimit(Call &c, const char *const (&keys)[3], const char *const (&labels)[3], uint16_t code)
{
    float ohms = 0.0F;
    float celsius = 0.0F;
    Status s = chip().codeToResistance(code, ohms);
    c.value(keys[0], code, named(labels[0]));
    c.value(keys[1], steps(ohms), named(labels[1], 3, "ohm"));
    if (s.ok())
    {
        s = chip().resistanceToTemperature(ohms, celsius);
    }
    s.ok() ? c.value(keys[2], steps(celsius), named(labels[2], 3, "C")) : c.value(keys[2], "none", named(labels[2]));
}

void showLimits(Call &c, const MAX31865FaultThresholds &limits)
{
    showLimit(c, {"low_code", "low_mohm", "low_mc"}, {"low code", "low resistance", "low temperature"}, limits.lowCode);
    showLimit(c, {"high_code", "high_mohm", "high_mc"}, {"high code", "high resistance", "high temperature"}, limits.highCode);
}

void showFaults(Call &c, const MAX31865FaultStatus &faults)
{
    c.hexValue("faults", faults.raw, 2);
    c.value("high", yesNo(faults.highThreshold), named("RTD above the high threshold"));
    c.value("low", yesNo(faults.lowThreshold), named("RTD below the low threshold"));
    c.value("refin_high", yesNo(faults.refinHigh), named("REFIN- above 0.85 VBIAS"));
    c.value("refin_low", yesNo(faults.refinLow), named("REFIN- low, FORCE- open"));
    c.value("rtdin_low", yesNo(faults.rtdinLow), named("RTDIN- low, FORCE- open"));
    c.value("voltage", yesNo(faults.overUnderVoltage), named("over- or undervoltage"));
}

/** DeviceFault is an answer of the sensor, its values are good. */
bool wasRead(const Result &r)
{
    return r.ok() || r.number == static_cast<int32_t>(MAX31865Error::DeviceFault);
}

Result showSample(Call &c, const Result &r, const MAX31865Sample &sample)
{
    if ((sample.flags & MAX31865_SAMPLE_FLAG_FRAME_VALID) != 0U)
    {
        c.value("sample", sample.sampleCounter);
        c.value("code", sample.rawCode);
    }
    if ((sample.flags & MAX31865_SAMPLE_FLAG_DATA_VALID) != 0U)
    {
        c.value("res_mohm", steps(sample.resistanceOhms), named("resistance", 3, "ohm"));
        c.value("temp_mc", steps(sample.temperatureC), named("temperature", 3, "C"));
    }
    if ((sample.flags & MAX31865_SAMPLE_FLAG_FAULT_STATUS) != 0U)
    {
        c.hexValue("faults", sample.faultStatus.raw, 2);
    }
    return r;
}

void showState(Call &c) { c.value("state", max31865StateName(chip().state())); }

// ---------------------------------------------------------------- console and driver

Result status(Call &c)
{
    const MAX31865Health h = chip().health();
    const Status last = chip().lastOperationStatus();
    showState(c);
    c.value("health", max31865DriverStateName(h.driverState));
    c.value("online", yesNo(h.online));
    c.value("known", yesNo(h.configurationKnown), named("settings known"));
    c.value("last", answer(last).name, named("last driver call"));
    c.value("last_detail", last.detail);
    c.value("samples", h.sampleFrameSuccessCount);
    h.hasLastFaultStatus ? c.hexValue("faults", h.lastFaultStatus, 2) : c.value("faults", "unknown");
    return {};
}

Result health(Call &c)
{
    const MAX31865Health h = chip().health();
    c.value("offline_after", h.offlineThreshold, named("OFFLINE after failures in a row"));
    c.value("failures_in_row", h.consecutiveFailures);
    c.value("good_calls", h.trackedSuccessCount);
    c.value("failed_calls", h.trackedFailureCount);
    c.value("frames", h.sampleFrameAttemptCount, named("result frames"));
    c.value("good_frames", h.sampleFrameSuccessCount);
    c.value("failed_frames", h.sampleFrameFailureCount);
    c.value("no_data", h.noDataCount);
    c.value("dropped", h.droppedSampleCount);
    c.value("overruns", h.overrunCount);
    c.row();
    c.value("lock_timeouts", h.busLockTimeoutCount);
    c.value("lock_errors", h.busLockFailureCount);
    c.value("spi_errors", h.spiTransferFailureCount);
    c.value("cs_errors", h.chipSelectFailureCount);
    c.value("gpio_errors", h.gpioFailureCount);
    c.value("drdy_timeouts", h.drdyTimeoutCount);
    c.value("timeouts", h.operationTimeoutCount);
    c.value("faults_seen", h.faultObservationCount);
    c.value("threshold_faults", h.thresholdFaultObservationCount);
    c.value("reference_faults", h.referenceFaultObservationCount);
    c.value("voltage_faults", h.voltageFaultObservationCount);
    c.row();
    h.hasLastOkMs ? c.value("last_ok_ms", h.lastOkMs) : c.value("last_ok_ms", "none");
    h.hasLastErrorMs ? c.value("last_error_ms", h.lastErrorMs) : c.value("last_error_ms", "none");
    h.hasLastSampleTimestamp ? c.value("last_sample_us", h.lastSampleTimestampUs) : c.value("last_sample_us", "none");
    return {};
}

Result resetStats(Call &)
{
    chip().clearLifetimeCounters();
    return {};
}

Result wiring(Call &c)
{
    const MAX31865Pins &pins = app->board.pins;
    c.value("sck", pins.sck);
    c.value("miso", pins.miso);
    c.value("mosi", pins.mosi);
    c.value("cs", pins.chipSelect);
    pins.dataReady == MAX31865_PIN_UNUSED ? c.value("drdy", "none") : c.value("drdy", pins.dataReady);
    c.value("spi_hz", app->board.spiClockHz);
    c.value("spi_max_hz", max31865_cmd::SPI_MAX_HZ);
    return {};
}

Result showTimeout(Call &c)
{
    c.value("timeout_ms", limit());
    return {};
}

Result setTimeout(Call &c)
{
    app->timeoutMs = static_cast<uint32_t>(c.integer(0));
    return {};
}

Result setOffline(Call &c) { return answer(chip().setOfflineThreshold(static_cast<uint8_t>(c.integer(0)))); }

Result init(Call &c)
{
    if (!app->setup.ok())
    {
        return answer(app->setup);
    }
    chip().end();
    MAX31865BeginConfig config = app->config;
    config.defaultOperationTimeoutMs = limit();
    config.transport.transfer = transfer;
    config.transport.sleepMs = sleepMs;
    return written(c, chip().begin(config));
}

Result end(Call &)
{
    chip().end();
    return {};
}

Result recover(Call &c) { return written(c, chip().recover(limit())); }
Result invalidate(Call &) { return answer(chip().invalidateDeviceState()); }

// ---------------------------------------------------------------- settings

Result config(Call &c)
{
    Settings found;
    const Status s = readSettings(found);
    if (!s.ok())
    {
        return answer(s);
    }
    c.hexValue("config", found.config, 2);
    c.value("bias", (found.config & max31865_cmd::CONFIG_BIAS) != 0U ? "on" : "off");
    c.value("mode", (found.config & max31865_cmd::CONFIG_AUTO) != 0U ? "continuous" : "off");
    c.value("wire", (found.config & max31865_cmd::CONFIG_3WIRE) != 0U ? "3" : "2/4");
    c.value("filter_hz", (found.config & max31865_cmd::CONFIG_FILTER_50HZ) != 0U ? 50 : 60);
    showLimits(c, found.limits);
    return {};
}

Result probe(Call &c)
{
    Settings found;
    const Status s = readSettings(found);
    if (!s.ok())
    {
        return answer(s);
    }
    const Settings want = wantedSettings();
    c.value("identity", "none");
    c.value("match", yesNo(found == want));
    c.hexValue("config", found.config, 2);
    c.hexValue("want_config", want.config, 2);
    c.value("low_code", found.limits.lowCode);
    c.value("want_low_code", want.limits.lowCode);
    c.value("high_code", found.limits.highCode);
    c.value("want_high_code", want.limits.highCode);
    return found == want ? Result{} : different(found);
}

void showRtd(Call &c)
{
    const MAX31865RtdConfig rtd = chip().rtdConfig();
    c.value("rref_mohm", steps(rtd.referenceResistorOhms), named("RREF", 3, "ohm"));
    c.value("r0_mohm", steps(rtd.nominalResistanceOhms), named("R0", 3, "ohm"));
    c.value("tau_us", rtd.inputFilterTimeConstantUs, named("input filter RC", 0, "us"));
    c.value("min_mc", steps(rtd.minimumTemperatureC), named("lowest temperature", 3, "C"));
    c.value("max_mc", steps(rtd.maximumTemperatureC), named("highest temperature", 3, "C"));
    c.value("cvd_a_e9", steps(rtd.coefficients.a, 1e9), named("CVD A", 9));
    c.value("cvd_b_e12", steps(rtd.coefficients.b, 1e12), named("CVD B", 12));
    c.value("cvd_c_e17", steps(rtd.coefficients.c, 1e17), named("CVD C", 17));
}

Result settings(Call &c)
{
    const MAX31865DeviceConfig want = chip().desiredConfiguration();
    c.value("wire", static_cast<uint8_t>(want.wireMode));
    c.value("filter_hz", want.filter == MAX31865Filter::Hz50 ? 50 : 60);
    c.value("bias", want.biasEnabled ? "on" : "off");
    showLimits(c, want.thresholds);
    c.row();
    showRtd(c);
    return {};
}

Result timing(Call &c)
{
    c.value("first_ms", chip().singleConversionTimeMs(), named("one-shot or first result", 0, "ms"));
    c.value("next_ms", chip().continuousConversionTimeMs(), named("later results", 0, "ms"));
    c.value("settle_us", chip().biasSettleTimeUs(), named("wait after VBIAS on", 0, "us"));
    c.value("timeout_ms", chip().defaultOperationTimeoutMs(), named("default limit of init", 0, "ms"));
    return {};
}

constexpr MAX31865WireMode WIRES[] = {MAX31865WireMode::TwoWire, MAX31865WireMode::ThreeWire, MAX31865WireMode::FourWire};
constexpr MAX31865Filter FILTERS[] = {MAX31865Filter::Hz50, MAX31865Filter::Hz60};

MAX31865FaultThresholds codes(const Call &c, size_t place)
{
    return {static_cast<uint16_t>(c.integer(place)), static_cast<uint16_t>(c.integer(place + 1U))};
}
float thousandths(const Call &c, size_t place) { return static_cast<float>(static_cast<double>(c.integer(place)) / 1000.0); }

Result setBias(Call &c) { return written(c, chip().setBias(c.isOn(0), limit())); }
Result setWire(Call &c) { return written(c, chip().setWireMode(WIRES[c.choice(0)], limit())); }
Result setFilter(Call &c) { return written(c, chip().setFilter(FILTERS[c.choice(0)], limit())); }
Result setWireFilter(Call &c)
{
    return written(c, chip().configureMeasurement(WIRES[c.choice(0)], FILTERS[c.choice(1)], limit()));
}
Result apply(Call &c)
{
    const MAX31865DeviceConfig want{WIRES[c.choice(0)], FILTERS[c.choice(1)], c.isOn(2), codes(c, 3)};
    return written(c, chip().applyConfiguration(want, limit()));
}
Result setLimitCodes(Call &c) { return written(c, chip().setFaultThresholdsRaw(codes(c, 0), limit())); }
Result setLimitOhms(Call &c)
{
    return written(c, chip().setFaultThresholdsResistance(thousandths(c, 0), thousandths(c, 1), limit()));
}
Result setLimitCelsius(Call &c)
{
    return written(c, chip().setFaultThresholdsTemperature(thousandths(c, 0), thousandths(c, 1), limit()));
}

/** The chip keeps the codes of its thresholds, so new components give them another meaning in ohm and degrees. */
Result changeRtd(Call &c, const MAX31865RtdConfig &rtd)
{
    const Result r = answer(chip().setRtdConfig(rtd));
    if (r.ok())
    {
        c.line("The thresholds in the chip now mean:");
        showLimits(c, chip().desiredConfiguration().thresholds);
    }
    return r;
}
Result setRtd(Call &c)
{
    MAX31865RtdConfig rtd = chip().rtdConfig();
    rtd.referenceResistorOhms = thousandths(c, 0);
    rtd.nominalResistanceOhms = thousandths(c, 1);
    rtd.inputFilterTimeConstantUs = static_cast<uint32_t>(c.integer(2));
    return changeRtd(c, rtd);
}
Result setRtdRange(Call &c)
{
    MAX31865RtdConfig rtd = chip().rtdConfig();
    rtd.minimumTemperatureC = thousandths(c, 0);
    rtd.maximumTemperatureC = thousandths(c, 1);
    return changeRtd(c, rtd);
}
Result setCvd(Call &c)
{
    MAX31865RtdConfig rtd = chip().rtdConfig();
    rtd.coefficients = {c.real(0), c.real(1), c.real(2)};
    return changeRtd(c, rtd);
}

// ---------------------------------------------------------------- measuring

/** After a missing result the driver still waits for it. Here nobody else would end that. */
Result oneShot(Call &c, MAX31865Sample &sample)
{
    const Result r = answer(chip().readOneShot(sample, limit()));
    if (chip().state() == State::Converting)
    {
        c.cleanup(answer(chip().stop(limit())));
    }
    return r;
}

Result read(Call &c)
{
    MAX31865Sample sample{};
    const Result r = chip().state() == State::Converting ? answer(chip().readSingle(sample, limit())) : oneShot(c, sample);
    return showSample(c, r, sample);
}

/** A stop while the driver waited for VBIAS counts now, so the chip must not go on. */
Result started(Call &c, const Status &s)
{
    if (s.ok() && app->isJob && !c.keepGoing())
    {
        c.cleanup(answer(chip().stop(limit())));
    }
    return answer(s);
}
Result start(Call &c) { return started(c, chip().startContinuous(limit())); }
Result trigger(Call &c) { return started(c, chip().triggerSingleConversion(limit())); }

/** In continuous mode the driver does not compare the settings here, so a restart of the chip shows now. */
Result stop(Call &c)
{
    Result r = answer(chip().stop(limit()));
    if (r.ok())
    {
        r = compareSettings();
    }
    c.verified(r.ok());
    return r;
}

Result ready(Call &c)
{
    bool isReady = false;
    const Result r = answer(chip().dataReady(isReady, limit()));
    c.value("ready", r, yesNo(isReady));
    return r;
}
Result poll(Call &c)
{
    MAX31865Sample sample{};
    const Result r = answer(chip().poll(sample, limit()));
    return showSample(c, r, sample);
}
Result latest(Call &c)
{
    MAX31865Sample sample{};
    const Result r = answer(chip().readSample(sample, limit()));
    return showSample(c, r, sample);
}

/** A test only starts if the chip holds the settings of the driver, and puts them back at its end, also after an error or a stop. */
template <Function F>
auto test(Call &c)
{
    const Result before = compareSettings();
    if (!before.ok())
    {
        return before;
    }
    Result r = F(c);
    if (chip().state() == State::Converting)
    {
        const Result stopped = answer(chip().stop(limit()));
        r = r.ok() ? stopped : r;
    }
    if (chip().state() == State::Fault)
    {
        c.cleanup(answer(chip().recover(limit())));
    }
    const Result after = compareSettings();
    c.restored(after.ok());
    return r.ok() ? after : r;
}

Result stress(Call &c)
{
    const uint32_t count = static_cast<uint32_t>(c.integer(0));
    Samples samples("temp_mc", 3, "C");
    startSamples(c, count, 0U);
    for (uint32_t i = 0U; i < count && goOn(c) && chip().state() == State::Ready; ++i)
    {
        MAX31865Sample sample{};
        const Result r = oneShot(c, sample);
        c.sample(samples, r, steps(sample.temperatureC));
        if (samples.count() == 100U)
        {
            c.row(samples);
        }
    }
    c.row(samples);
    return {};
}

Result stream(Call &c)
{
    const uint32_t count = static_cast<uint32_t>(c.integer(0));
    const uint32_t pauseMs = static_cast<uint32_t>(c.integer(1));
    startSamples(c, count, pauseMs);
    const Result r = answer(chip().startContinuous(limit()));
    for (uint32_t i = 0U; i < count && goOn(c, i == 0U ? 0U : pauseMs) && chip().state() == State::Converting; ++i)
    {
        MAX31865Sample sample{};
        const Result got = answer(chip().readSingle(sample, limit()));
        c.sample(got);
        (void)showSample(c, got, sample);
        c.row();
    }
    return r;
}

/** The driver writes a pattern to the low threshold, compares it and puts the old value back. */
Result selftest(Call &c)
{
    uint8_t found = 0U;
    const Result r = answer(chip().registerReadbackTest(found, limit()));
    if (r.ok())
    {
        c.hexValue("read_back", found, 2);
    }
    return r;
}

// ---------------------------------------------------------------- faults

Result showCheck(Call &c, const Result &r, const MAX31865FaultStatus &faults)
{
    if (wasRead(r))
    {
        showFaults(c, faults);
    }
    return r;
}
Result flags(Call &c)
{
    MAX31865FaultStatus faults{};
    const Result r = answer(chip().readFaultStatus(faults, limit()));
    return showCheck(c, r, faults);
}
/** The driver reads nothing after its request, a fault that is still there comes back at once. */
Result clearFaults(Call &c)
{
    const Result r = answer(chip().clearFaults(limit()));
    return r.ok() ? flags(c) : r;
}
template <Status (MAX31865::*Cycle)(MAX31865FaultStatus &, uint32_t)>
auto faultCycle(Call &c)
{
    MAX31865FaultStatus faults{};
    const Result r = answer((chip().*Cycle)(faults, limit()));
    c.verified(wasRead(r)); // the driver gives the faults only when it has compared the settings
    return showCheck(c, r, faults);
}

// ---------------------------------------------------------------- registers

void showRegister(Call &c, uint8_t address, uint8_t value)
{
    c.value("addr", address);
    c.value("name", max31865RegisterName(address));
    c.hexValue("value", value, 2);
    c.row();
}
Result readRegister(Call &c)
{
    const uint8_t address = static_cast<uint8_t>(c.integer(0));
    uint8_t value = 0U;
    const Result r = answer(chip().readRegister(address, value, limit()));
    if (r.ok())
    {
        showRegister(c, address, value);
    }
    return r;
}
Result readRegisters(Call &c)
{
    const uint8_t first = static_cast<uint8_t>(c.integer(0));
    const size_t count = static_cast<size_t>(c.integer(1));
    uint8_t values[max31865_cmd::NUM_REGISTERS]{};
    const Result r = answer(chip().readRegisters(first, values, count, limit()));
    for (size_t i = 0U; i < count && r.ok(); ++i)
    {
        showRegister(c, static_cast<uint8_t>(first + i), values[i]);
    }
    return r;
}
Result dump(Call &c)
{
    MAX31865RegisterDump rows[max31865_cmd::NUM_REGISTERS]{};
    size_t count = 0U;
    const Result r = answer(chip().dumpRegisters(rows, std::size(rows), count, limit()));
    for (size_t i = 0U; i < count && r.ok(); ++i)
    {
        showRegister(c, rows[i].address, rows[i].value);
    }
    return r;
}
Result writeRegister(Call &c)
{
    return written(c, chip().writeRegister(static_cast<uint8_t>(c.integer(0)), static_cast<uint8_t>(c.integer(1)), limit()));
}
Result writeRegisterVerified(Call &c)
{
    const uint8_t address = static_cast<uint8_t>(c.integer(0));
    uint8_t found = 0U;
    const Status s = chip().writeRegisterVerified(address, static_cast<uint8_t>(c.integer(1)), found, limit());
    if (s.ok())
    {
        showRegister(c, address, found);
    }
    return written(c, s);
}
Result defaults(Call &c) { return written(c, chip().restoreWritableDefaults(limit())); }

// ---------------------------------------------------------------- reads of the driver that judge the chip

Result driverProbe(Call &c)
{
    MAX31865DeviceInfo info{};
    const Status s = chip().probe(info, limit());
    if (s.ok() || s.code == MAX31865Error::ProbeMismatch)
    {
        c.value("match", yesNo(info.configurationMatches));
        c.hexValue("config", info.rawConfig, 2);
        c.hexValue("low_reg", info.rawLowThresholdRegister, 4);
        c.hexValue("high_reg", info.rawHighThresholdRegister, 4);
        showFaults(c, MAX31865::decodeFaultStatus(info.rawFaultStatus));
    }
    showState(c);
    return answer(s);
}
Result driverConfig(Call &c)
{
    MAX31865Settings found{};
    const Result r = answer(chip().readConfiguration(found, limit()));
    if (r.ok())
    {
        c.hexValue("config", found.rawConfig, 2);
        c.value("wire", static_cast<uint8_t>(found.deviceConfig.wireMode));
        c.value("filter_hz", found.deviceConfig.filter == MAX31865Filter::Hz50 ? 50 : 60);
        c.value("bias", found.deviceConfig.biasEnabled ? "on" : "off");
        c.value("mode", found.conversionMode == MAX31865ConversionMode::Continuous ? "continuous" : "off");
        c.value("one_shot", yesNo(found.oneShotActive), named("one-shot runs"));
        c.value("fault_cycle", static_cast<uint8_t>(found.faultCycle) >> 2U);
        showLimits(c, found.deviceConfig.thresholds);
    }
    showState(c);
    return r;
}
Result driverLimits(Call &c)
{
    MAX31865FaultThresholds raw{};
    float low = 0.0F;
    float high = 0.0F;
    Status s;
    switch (c.choice(0))
    {
        case 0U:
            s = chip().readFaultThresholdsRaw(raw, limit());
            c.value("low_code", answer(s), raw.lowCode);
            c.value("high_code", answer(s), raw.highCode);
            break;
        case 1U:
            s = chip().readFaultThresholdsResistance(low, high, limit());
            c.value("low_mohm", answer(s), steps(low), named("low resistance", 3, "ohm"));
            c.value("high_mohm", answer(s), steps(high), named("high resistance", 3, "ohm"));
            break;
        default:
            s = chip().readFaultThresholdsTemperature(low, high, limit());
            c.value("low_mc", answer(s), steps(low), named("low temperature", 3, "C"));
            c.value("high_mc", answer(s), steps(high), named("high temperature", 3, "C"));
            break;
    }
    showState(c);
    return answer(s);
}

// ---------------------------------------------------------------- calculation

void showOhms(Call &c, const Status &s, float ohms) { c.value("res_mohm", answer(s), steps(ohms), named("resistance", 3, "ohm")); }
void showCelsius(Call &c, const Status &s, float celsius) { c.value("temp_mc", answer(s), steps(celsius), named("temperature", 3, "C")); }

Result convertCode(Call &c)
{
    const uint16_t code = static_cast<uint16_t>(c.integer(0));
    float ratio = 0.0F;
    float ohms = 0.0F;
    float celsius = 0.0F;
    Status s = MAX31865::codeToRatio(code, ratio);
    c.value("ratio_e6", answer(s), steps(ratio, 1e6), named("ratio", 6));
    s = chip().codeToResistance(code, ohms);
    showOhms(c, s, ohms);
    s = chip().resistanceToTemperature(ohms, celsius);
    showCelsius(c, s, celsius);
    return {};
}
Result convertOhms(Call &c)
{
    const float ohms = thousandths(c, 0);
    uint16_t code = 0U;
    float celsius = 0.0F;
    Status s = chip().resistanceToCode(ohms, code);
    c.value("code", answer(s), code);
    s = chip().resistanceToTemperature(ohms, celsius);
    showCelsius(c, s, celsius);
    return {};
}
Result convertCelsius(Call &c)
{
    const float celsius = thousandths(c, 0);
    uint16_t code = 0U;
    float ohms = 0.0F;
    Status s = chip().temperatureToResistance(celsius, ohms);
    showOhms(c, s, ohms);
    s = chip().temperatureToCode(celsius, code);
    c.value("code", answer(s), code);
    return {};
}

// ---------------------------------------------------------------- table
// VBIAS and conversions send a current through the sensor. That is class setting: the chip switches nothing outside,
// the sensor is made for this current, and it ends with the power.
constexpr Row TABLE[] = {
    HELP, VERSION, STATUS(status), RESULT, CANCEL, COLOR,
    Row("timeout", "", Class::Cached, "console", "Limit of one driver call", showTimeout),
    Row("timeout", "<ms:1..86400000>", Class::Setting, "console", "Set it, a one-shot needs about 80 ms", setTimeout).example("timeout 250"),
    Row("wiring", "", Class::Cached, "console", "Pins and SPI clock of this program", wiring),

    Row("read", "", Class::Clears, "measure", "New conversion, or the next result while the chip measures", waits<read>),
    Row("start", "", Class::Setting, "measure", "Measure all the time, VBIAS on", waits<start>),
    Row("trigger", "", Class::Setting, "measure", "Start one conversion and do not wait", waits<trigger>),
    Row("ready", "", Class::Read, "measure", "Is there a new result?", ready),
    Row("poll", "", Class::Clears, "measure", "Take the new result, NoData if there is none", waits<poll>),
    Row("latest", "", Class::Clears, "measure", "Read the result registers now, the value may be old", latest),
    Row("stop", "", Class::Setting, "measure", "End measuring, VBIAS as set with bias", waits<stop>),

    Row("init", "", Class::Setting, "chip", "Write the settings of the start and forget all changes", waits<init>).alias("begin"),
    Row("recover", "", Class::Setting, "chip", "Write the settings of the driver again and compare", waits<recover>),
    Row("probe", "", Class::Read, "chip", "Compare chip and driver, also finds a restart of the chip", probe),
    Row("config", "", Class::Read, "chip", "Read all settings from the chip", config),
    Row("settings", "", Class::Cached, "chip", "Settings and components that the driver uses", settings),
    Row("timing", "", Class::Cached, "chip", "Conversion and settling times", timing),
    Row("health", "", Class::Cached, "chip", "Counters and last times of the driver", health),
    Row("stats reset", "", Class::Cached, "chip", "Set the counters of health to zero", resetStats),
    Row("offline", "<failures:1..255>", Class::Setting, "chip", "OFFLINE after so many in a row", setOffline).example("offline 5"),
    Row("invalidate", "", Class::Setting, "chip", "Tell the driver that the chip can have restarted", invalidate),
    Row("end", "", Class::Setting, "chip", "Forget the chip without a transfer, use stop before", end),

    Row("bias", "<on|off>", Class::Setting, "set", "VBIAS between conversions", waits<setBias>).example("bias off"),
    Row("wire", "<2|3|4>", Class::Setting, "set", "Wires of the sensor", waits<setWire>).example("wire 4"),
    Row("wire", "<2|3|4> <50|60>", Class::Setting, "set", "Wires and notch in one write", waits<setWireFilter>).example("wire 4 60"),
    Row("filter", "<50|60>", Class::Setting, "set", "Notch in Hz", waits<setFilter>).example("filter 60"),
    Row("thresholds raw", "<low:0..32767> <high:0..32767>", Class::Setting, "thresholds", "Fault thresholds as codes", waits<setLimitCodes>)
        .example("thresholds raw 0 32767"),
    Row("thresholds ohm", "<low:0.000..10000.000> <high:0.000..10000.000>", Class::Setting, "thresholds", "The same in ohm", waits<setLimitOhms>)
        .example("thresholds ohm 80 140.5"),
    Row("thresholds c", "<low:-273.150..2000.000> <high:-273.150..2000.000>", Class::Setting, "thresholds", "In degrees C", waits<setLimitCelsius>)
        .example("thresholds c -40 125"),
    Row("apply", "<wire:2|3|4> <50|60> <bias:on|off> <low:0..32767> <high:0..32767>", Class::Setting, "set", "All at once", waits<apply>)
        .example("apply 4 60 off 0 32767"),

    Row("rtd", "<rref:350.000..10000.000> <r0:0.001..10000.000> <tau_us:0..409000000>", Class::Setting, "sensor", "Components", setRtd)
        .example("rtd 400 100 1000"),
    Row("rtd range", "<min_c:-273.150..2000.000> <max_c:-273.150..2000.000>", Class::Setting, "sensor", "Lowest, highest C", setRtdRange)
        .example("rtd range -200 850"),
    Row("cvd", "<a:float> <b:float> <c:float>", Class::Setting, "sensor", "Coefficients of the sensor", setCvd)
        .example("cvd 3.9083e-3 -5.775e-7 -4.18301e-12"),
    Row("convert code", "<0..32767>", Class::Cached, "convert", "Code to ohm and C", convertCode).example("convert code 8192"),
    Row("convert ohm", "<0.000..10000.000>", Class::Cached, "convert", "Resistance to code and C", convertOhms).example("convert ohm 100"),
    Row("convert c", "<-273.150..2000.000>", Class::Cached, "convert", "Temperature to ohm and code", convertCelsius).example("convert c 25.5"),

    Row("flags", "", Class::Read, "fault", "Read the fault status, it stays latched", waits<flags>).alias("faults"),
    Row("fault-clear", "", Class::Clears, "fault", "Clear the latch and read it again", waits<clearFaults>),
    Row("fault-auto", "", Class::Setting, "fault", "Automatic fault cycle, RC up to 100 us", waits<faultCycle<&MAX31865::runAutomaticFaultDetection>>),
    Row("fault-manual", "", Class::Setting, "fault", "Fault cycle with the timing for a larger RC", waits<faultCycle<&MAX31865::runManualFaultDetection>>),

    Row("reg read", "<addr:0..7>", Class::Clears, "reg", "Read one, 1 and 2 take the result", readRegister).example("reg read 0"),
    Row("reg read", "<addr:0..7> <count:1..8>", Class::Clears, "reg", "Read several", readRegisters).example("reg read 3 4"),
    Row("reg dump", "", Class::Clears, "reg", "Read all, takes the result", dump),
    Row("reg write", "<addr:0..7> <value:0..255>", Class::Setting, "reg", "Write 0 or 3 to 6", waits<writeRegister>).example("reg write 6 0x40"),
    Row("reg verify", "<addr:0..7> <value:0..255>", Class::Setting, "reg", "Write and show what it holds", waits<writeRegisterVerified>)
        .example("reg verify 6 0x40"),
    Row("reg defaults", "", Class::Setting, "reg", "Write the power-on values, clear the fault latch", waits<defaults>),

    Row("driver probe", "", Class::Read, "driver", "As probe, but a difference puts the driver into Fault", driverProbe),
    Row("driver config", "", Class::Read, "driver", "As config, a difference puts it into Fault", driverConfig),
    Row("driver thresholds", "<raw|ohm|c>", Class::Read, "driver", "The thresholds alone, the same rule", driverLimits).example("driver thresholds raw"),

    Row("stress", "<count:1..100000>", Class::Setting, "tests", "One-shots, one row for 100", waits<test<stress>>).example("stress 200"),
    Row("stream", "<count:1..100000> <pause_ms:0..60000>", Class::Setting, "tests", "Measure all the time, one row each", waits<test<stream>>)
        .example("stream 10 100"),
    Row("selftest", "", Class::Setting, "tests", "Write a pattern, compare it, put the old value back", waits<test<selftest>>),
};
static_assert(firstBadRow(TABLE) == -1);
} // namespace

Max31865Console::Max31865Console(const Max31865Board &mainBoard)
    : board(mainBoard),
      identity{"MAX31865", MAX31865Version::VERSION, mainBoard.commit, mainBoard.clean, "MAX31865", "config,thresholds"},
      console(mainBoard.port, identity, TABLE),
      driver(),
      config(max31865DefaultBeginConfig()),
      setup(MAX31865Status::Ok())
{
    app = this;
}

void Max31865Console::start(const MAX31865BeginConfig &startConfig, const MAX31865Status &wired)
{
    config = startConfig;
    setup = wired;
    timeoutMs = startConfig.defaultOperationTimeoutMs;
    console.effect(Effect::None); // every transfer reports from now on, so a command without one changes nothing
    console.start(waits<init>);
}

void Max31865Console::poll()
{
    work();
    console.poll();
}

const Row *Max31865Console::table(size_t &rows)
{
    rows = std::size(TABLE);
    return TABLE;
}
