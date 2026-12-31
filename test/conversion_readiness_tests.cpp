#include "support/DriverFixture.h"
#include "support/TestHarness.h"

#include <initializer_list>
#include <string.h>

using namespace max31865_test;

namespace {

bool triggerPollAndMetadataConsumeExactlyOneOneShot()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8192U));
    fixture.scripted.resetLog();
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(fixture.scripted.device().oneShotActive());
    CHECK_EQ(1U, fixture.scripted.device().rtdReadAcknowledgeCount());

    bool ready = true;
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(!ready);
    MAX31865Sample untouched{};
    memset(&untouched, 0xA5, sizeof(untouched));
    const MAX31865Sample before = untouched;
    CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(untouched).code);
    CHECK(memcmp(&untouched, &before, sizeof(untouched)) == 0);
    CHECK_EQ(1U, fixture.driver.health().noDataCount);

    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    MAX31865ReadOptions options{};
    options.hasReadyTimestamp = true;
    options.readyTimestampUs = 4242U;
    options.channelId = 7U;
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample, &options).ok());
    CHECK_EQ(0x4000U, sample.rawRegister);
    CHECK_EQ(8192U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    CHECK_NEAR(100.0F, sample.resistanceOhms, 0.001F);
    CHECK_NEAR(0.0F, sample.temperatureC, 0.01F);
    CHECK_EQ(7U, sample.channelId);
    CHECK_EQ(4242U, sample.readyTimestampUs);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_FRAME_VALID) != 0U);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_DATA_VALID) != 0U);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_READ_TIMESTAMP) != 0U);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_READY_TIMESTAMP) != 0U);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.sampleFrameAttemptCount);
    CHECK_EQ(1U, health.sampleFrameSuccessCount);
    CHECK_EQ(0U, health.sampleFrameFailureCount);
    CHECK(health.hasLastSampleTimestamp);
    CHECK_EQ(sample.readTimestampUs, health.lastSampleTimestampUs);

    // Consuming a split one-shot restores the desired idle image before Ready,
    // so configurationKnown and probe() remain truthful.
    CHECK_EQ(0U, static_cast<uint8_t>(
                     fixture.scripted.device().registerValue(
                         max31865_cmd::REG_CONFIG) &
                     max31865_cmd::CONFIG_BIAS));
    MAX31865DeviceInfo info{};
    CHECK(fixture.driver.probe(info).ok());
    CHECK(info.configurationMatches);
    CHECK(fixture.driver.stop(100U).ok());
    CHECK_EQ(0U, static_cast<uint8_t>(
                     fixture.scripted.device().registerValue(
                         max31865_cmd::REG_CONFIG) &
                     max31865_cmd::CONFIG_BIAS));
    return true;
}

bool immediateReadIsRejectedOnlyDuringArmedOneShot()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.device().forceReadySample(10000U);
    MAX31865Sample sample{};
    CHECK(fixture.driver.readSample(sample).ok());
    CHECK_EQ(10000U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);

    CHECK(fixture.scripted.device().enqueueSample(11000U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.resetLog();
    const uint32_t clockCalls = fixture.scripted.nowMsCallCount();
    memset(&sample, 0xA5, sizeof(sample));
    const MAX31865Sample before = sample;
    CHECK_EQ(MAX31865Error::InvalidState,
             fixture.driver.readSample(sample).code);
    CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK(fixture.driver.stop(100U).ok());
    return true;
}

bool readSingleWaitIsBoundedAndTimeoutLeavesConversionStoppable()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(9000U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    MAX31865Sample sample{};
    memset(&sample, 0x5A, sizeof(sample));
    const MAX31865Sample before = sample;
    const uint64_t startUs = fixture.scripted.timeUs();
    CHECK_EQ(MAX31865Error::DrdyTimeout,
             fixture.driver.readSingle(sample, 10U).code);
    CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
    CHECK(fixture.scripted.timeUs() - startUs <= 10000U);
    CHECK_EQ(1U, fixture.driver.health().drdyTimeoutCount);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(fixture.driver.stop(100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    return true;
}

bool compositeOneShotRestoresIdleBiasAndCommitsMetadata()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8192U));
    MAX31865ReadOptions options{true, 5000U, 2U};
    MAX31865Sample sample{};
    CHECK(fixture.driver.readOneShot(sample, 100U, &options).ok());
    CHECK_EQ(8192U, sample.rawCode);
    CHECK_EQ(2U, sample.channelId);
    CHECK_EQ(5000U, sample.readyTimestampUs);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK_EQ(0U, static_cast<uint8_t>(
                     fixture.scripted.device().registerValue(
                         max31865_cmd::REG_CONFIG) &
                     (max31865_cmd::CONFIG_AUTO |
                      max31865_cmd::CONFIG_ONE_SHOT |
                      max31865_cmd::CONFIG_BIAS)));
    CHECK(!fixture.scripted.device().conversionRunning());
    return true;
}

bool continuousDrdySamplingRemainsArmedAcrossReads()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(7000U));
    CHECK(fixture.scripted.device().enqueueSample(7100U));
    CHECK(fixture.driver.startContinuous(100U).ok());
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(fixture.scripted.device().continuousConversion());

    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    bool ready = false;
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    MAX31865Sample first{};
    CHECK(fixture.driver.poll(first).ok());
    CHECK_EQ(7000U, first.rawCode);
    CHECK_EQ(1U, first.sampleCounter);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());

    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(!ready);
    fixture.scripted.advanceTimeMs(
        max31865_cmd::CONTINUOUS_CONVERSION_60HZ_MS);
    MAX31865Sample second{};
    CHECK(fixture.driver.poll(second).ok());
    CHECK_EQ(7100U, second.rawCode);
    CHECK_EQ(2U, second.sampleCounter);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(fixture.driver.stop(20U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(!fixture.scripted.device().conversionRunning());
    return true;
}

bool elapsedReadinessWorksWithoutDrdyAndTickPerformsNoCallbacks()
{
    DriverFixture fixture(false);
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8500U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    const uint32_t startMs = fixture.scripted.nowMs();
    fixture.scripted.resetLog();
    bool ready = true;
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(!ready);
    CHECK_EQ(0U, fixture.scripted.eventCount());

    fixture.driver.tick(startMs +
                        max31865_cmd::SINGLE_CONVERSION_60HZ_MS - 1U);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(!ready);
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    fixture.driver.tick(
        startMs + max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8500U, sample.rawCode);
    return true;
}

bool continuousTickAccountsForAllElapsedOverruns()
{
    DriverFixture fixture(false);
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8000U));
    CHECK(fixture.driver.startContinuous(100U).ok());
    const uint32_t startMs = fixture.scripted.nowMs();
    fixture.scripted.resetLog();
    fixture.driver.tick(
        startMs + max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    CHECK_EQ(0U, fixture.driver.health().overrunCount);
    fixture.driver.tick(
        startMs + max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U +
        (3U * max31865_cmd::CONTINUOUS_CONVERSION_60HZ_MS));
    CHECK_EQ(3U, fixture.driver.health().overrunCount);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

struct ContinuousFixture final : DriverFixture
{
    uint32_t startMs = 0U;

    explicit ContinuousFixture(bool hasDrdy = false) : DriverFixture(hasDrdy) {}

    bool start(MAX31865Filter filter = MAX31865Filter::Hz60,
               uint16_t thirdCode = 8200U)
    {
        config.initialDeviceConfig.filter = filter;
        CHECK(begin().ok());
        CHECK(scripted.device().enqueueSample(8000U));
        CHECK(scripted.device().enqueueSample(8100U));
        CHECK(scripted.device().enqueueSample(thirdCode));
        CHECK(driver.startContinuous(100U).ok());
        startMs = scripted.nowMs();
        return true;
    }

    // Include time already spent in the preceding driver calls.
    bool advanceTo(uint32_t elapsedMs, bool tick = false)
    {
        const uint32_t now = scripted.nowMs() - startMs;
        CHECK(now <= elapsedMs);
        scripted.advanceTimeMs(elapsedMs - now);
        CHECK_EQ(startMs + elapsedMs, scripted.nowMs());
        if (tick)
        {
            const uint32_t clockCalls = scripted.nowMsCallCount();
            const size_t events = scripted.eventCount();
            driver.tick(startMs + elapsedMs);
            CHECK_EQ(clockCalls, scripted.nowMsCallCount());
            CHECK_EQ(events, scripted.eventCount());
        }
        return true;
    }

    bool checkGuarded()
    {
        const auto before = driver.health();
        const auto acknowledgements = scripted.device().rtdReadAcknowledgeCount();
        const auto sleeps = scripted.matchingEventCount(EventKind::SleepMs);
        bool ready = true;
        CHECK(driver.dataReady(ready).ok());
        CHECK(!ready);
        CHECK_EQ(before.noDataCount, driver.health().noDataCount);

        MAX31865Sample sample{};
        memset(&sample, 0xA5, sizeof(sample));
        unsigned char sentinel[sizeof(sample)];
        memcpy(sentinel, &sample, sizeof(sample));
        CHECK_EQ(MAX31865Error::NoData, driver.poll(sample).code);
        CHECK(memcmp(&sample, sentinel, sizeof(sample)) == 0);
        CHECK_EQ(before.noDataCount + 1U, driver.health().noDataCount);
        CHECK_EQ(MAX31865Error::NoData, driver.readSingle(sample, 0U).code);
        CHECK(memcmp(&sample, sentinel, sizeof(sample)) == 0);

        const auto after = driver.health();
        CHECK_EQ(before.noDataCount + 2U, after.noDataCount);
        CHECK_EQ(before.hasLastSampleTimestamp, after.hasLastSampleTimestamp);
        CHECK_EQ(before.lastSampleTimestampUs, after.lastSampleTimestampUs);
        CHECK_EQ(before.sampleFrameAttemptCount, after.sampleFrameAttemptCount);
        CHECK_EQ(before.sampleFrameSuccessCount, after.sampleFrameSuccessCount);
        CHECK_EQ(before.sampleFrameFailureCount, after.sampleFrameFailureCount);
        CHECK_EQ(before.droppedSampleCount, after.droppedSampleCount);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.consecutiveFailures, after.consecutiveFailures);
        CHECK_EQ(acknowledgements, scripted.device().rtdReadAcknowledgeCount());
        CHECK_EQ(sleeps, scripted.matchingEventCount(EventKind::SleepMs));
        return true;
    }
};

bool lateReadTrace(MAX31865Filter filter, bool tick, bool immediate)
{
    const uint32_t first = filter == MAX31865Filter::Hz60 ? 73U : 87U;
    const uint32_t next = filter == MAX31865Filter::Hz60 ? 92U : 109U;
    ContinuousFixture fixture;
    CHECK(fixture.start(filter));
    auto &device = fixture.scripted.device();
    MAX31865Sample sample{};
    CHECK(fixture.advanceTo(first, tick));
    const auto status = immediate ? fixture.driver.readSample(sample)
                                  : fixture.driver.poll(sample);
    CHECK(status.ok());
    CHECK_EQ(8100U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    CHECK_EQ(2U, device.conversionCount());
    CHECK(fixture.advanceTo(first + 1U, tick));
    CHECK(fixture.checkGuarded());
    CHECK_EQ(2U, device.conversionCount());
    CHECK(fixture.advanceTo(next - 1U, tick));
    CHECK(fixture.checkGuarded());
    CHECK_EQ(3U, device.conversionCount());
    CHECK(fixture.advanceTo(next, tick));
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8200U, sample.rawCode);
    CHECK_EQ(2U, sample.sampleCounter);
    CHECK_EQ(3U, device.conversionCount());
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

template<MAX31865Filter filter>
bool latePollCannotRepublishConversion()
{
    const bool options[] = {false, true};
    for (bool tick : options)
    {
        for (bool immediate : options)
        {
            CHECK(lateReadTrace(filter, tick, immediate));
        }
    }

    // Wired DRDY can prove a new result one millisecond before the guard.
    const uint32_t first = filter == MAX31865Filter::Hz60 ? 73U : 87U;
    const uint32_t next = filter == MAX31865Filter::Hz60 ? 91U : 108U;
    ContinuousFixture wired(true);
    CHECK(wired.start(filter));
    CHECK(wired.advanceTo(first));
    MAX31865Sample sample{};
    CHECK(wired.driver.poll(sample).ok());
    CHECK_EQ(8100U, sample.rawCode);
    CHECK(wired.advanceTo(first + 1U));
    CHECK(wired.checkGuarded());
    CHECK(wired.advanceTo(next));
    CHECK(wired.driver.poll(sample).ok());
    CHECK_EQ(8200U, sample.rawCode);
    CHECK_EQ(2U, sample.sampleCounter);
    CHECK(wired.driver.stop(20U).ok());
    return true;
}

bool checkLateElapsedCadence(bool immediate)
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    CHECK(fixture.scripted.device().enqueueSample(8300U));
    CHECK(fixture.advanceTo(100U));
    MAX31865Sample sample{};
    const auto status = immediate ? fixture.driver.readSample(sample)
                                  : fixture.driver.poll(sample);
    CHECK(status.ok());
    CHECK_EQ(8200U, sample.rawCode);
    CHECK_EQ(2U, fixture.driver.health().overrunCount);
    CHECK(fixture.checkGuarded());

    // The 110 ms cadence edge is pending until 119 ms. No second edge needed.
    CHECK(fixture.advanceTo(109U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(110U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(118U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(119U));
    bool ready = false;
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8300U, sample.rawCode);
    CHECK_EQ(2U, sample.sampleCounter);
    CHECK_EQ(2U, fixture.driver.health().overrunCount);
    // The next two nominal edges are 128 and 146, independent of both reads.
    CHECK(fixture.advanceTo(146U, true));
    CHECK_EQ(3U, fixture.driver.health().overrunCount);
    CHECK(fixture.advanceTo(146U, true));
    CHECK_EQ(3U, fixture.driver.health().overrunCount);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool lateElapsedReadPreservesContinuousCadence()
{
    return checkLateElapsedCadence(false);
}

bool gpioFailurePreservesReadinessOutputAndIsTracked()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ReadDrdy,
        1U,
        MAX31865Error::SpiTransferFailed)));
    bool ready = true;
    CHECK_EQ(MAX31865Error::GpioFailed, fixture.driver.dataReady(ready).code);
    CHECK(ready);
    CHECK_EQ(1U, fixture.driver.health().gpioFailureCount);
    CHECK_EQ(MAX31865DriverState::DEGRADED,
             fixture.driver.health().driverState);

    fixture.scripted.clearFailures();
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK_EQ(MAX31865DriverState::DEGRADED,
             fixture.driver.health().driverState);
    CHECK(fixture.driver.stop(20U).ok());
    CHECK_EQ(MAX31865DriverState::READY,
             fixture.driver.health().driverState);
    return true;
}

bool timedGpioFailureRetainsFailureAndDeadlineProvenance()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ReadDrdy,
        1U,
        MAX31865Error::GpioFailed,
        FailureEffect::NotApplied,
        10000U)));

    bool ready = true;
    CHECK_EQ(MAX31865Error::GpioFailed,
             fixture.driver.dataReady(ready, 10U).code);
    CHECK(ready);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.gpioFailureCount);
    CHECK_EQ(1U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(MAX31865State::Converting, health.state);

    // The wait for an uncertain one-shot reads the pin in another place.
    DriverFixture lost;
    CHECK(lost.begin().ok());
    CHECK(lost.driver.triggerSingleConversion(100U).ok());
    CHECK(lost.driver.invalidateDeviceState().ok());
    lost.scripted.advanceTimeMs(57U);
    lost.scripted.resetLog();
    CHECK(lost.scripted.addFailure(makeFailure(
        EventKind::ReadDrdy, 1U, MAX31865Error::GpioFailed)));
    CHECK_EQ(MAX31865Error::GpioFailed, lost.driver.recover(100U).code);
    CHECK_EQ(1U, lost.driver.health().gpioFailureCount);
    CHECK(lost.driver.recover(100U).ok());
    return true;
}

bool sampleTransferFailurePreservesOutputAndCountsDrop()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8192U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        1U,
        MAX31865Error::SpiTransferFailed)));
    MAX31865Sample sample{};
    memset(&sample, 0xA5, sizeof(sample));
    const MAX31865Sample before = sample;
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.poll(sample).code);
    CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.sampleFrameAttemptCount);
    CHECK_EQ(0U, health.sampleFrameSuccessCount);
    CHECK_EQ(1U, health.sampleFrameFailureCount);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK_EQ(1U, health.spiTransferFailureCount);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK(fixture.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    return true;
}

bool rtdReadDeassertFailureInvalidatesContinuousAndOneShotState()
{
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(8192U));
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(
            max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ChipSelectDeassert,
            1U,
            MAX31865Error::ChipSelectFailed)));
        MAX31865Sample sample{};
        memset(&sample, 0xA5, sizeof(sample));
        const MAX31865Sample before = sample;
        CHECK_EQ(
            MAX31865Error::ChipSelectFailed,
            fixture.driver.poll(sample).code);
        CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(MAX31865State::Fault, health.state);
        CHECK_EQ(MAX31865DriverState::OFFLINE, health.driverState);
        CHECK(!health.configurationKnown);
        CHECK(fixture.scripted.device().chipSelected());
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(9000U));
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(
            max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ChipSelectDeassert,
            1U,
            MAX31865Error::ChipSelectFailed)));
        MAX31865Sample sample{};
        memset(&sample, 0x5A, sizeof(sample));
        const MAX31865Sample before = sample;
        CHECK_EQ(
            MAX31865Error::ChipSelectFailed,
            fixture.driver.poll(sample).code);
        CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(MAX31865State::Fault, health.state);
        CHECK_EQ(MAX31865DriverState::OFFLINE, health.driverState);
        CHECK(!health.configurationKnown);
        CHECK(!fixture.scripted.device().chipSelected());
    }
    return true;
}

bool cleanupResynchronizesAmbiguousOneShotBeforeRecovery()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        4U,
        MAX31865Error::ChipSelectFailed)));

    const MAX31865Status trigger =
        fixture.driver.triggerSingleConversion(100U);
    CHECK_EQ(MAX31865Error::ChipSelectFailed, trigger.code);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK(!fixture.driver.health().configurationKnown);
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.device().oneShotActive());
    CHECK(!fixture.scripted.device().conversionRunning());

    // Cleanup first proves CS high, which commits the transferred D5 frame,
    // then uses the remaining whole-operation budget to wait out and drain the
    // quarantined result. Recovery only has to restore configuration proof.
    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    const uint64_t recoverStartedUs = fixture.scripted.timeUs();
    CHECK(fixture.driver.recover(200U).ok());
    const uint64_t recoverElapsedUs =
        fixture.scripted.timeUs() - recoverStartedUs;
    CHECK(recoverElapsedUs < 10000ULL);
    CHECK_EQ(EventKind::LockBus, fixture.scripted.event(0U).kind);
    CHECK_EQ(EventKind::ChipSelectDeassert, fixture.scripted.event(1U).kind);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.driver.health().configurationKnown);
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.device().oneShotActive());
    CHECK(!fixture.scripted.device().conversionRunning());
    CHECK_EQ(
        0U,
        static_cast<uint8_t>(
            fixture.scripted.device().registerValue(
                max31865_cmd::REG_CONFIG) &
            (max31865_cmd::CONFIG_ONE_SHOT |
             max31865_cmd::CONFIG_AUTO)));
    return true;
}

bool validOneShotFrameDroppedWhenIdleRestoreFails()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8192U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        2U,
        MAX31865Error::ChipSelectFailed)));

    MAX31865Sample sample{};
    memset(&sample, 0xA5, sizeof(sample));
    const MAX31865Sample before = sample;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.poll(sample).code);
    CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
    MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.sampleFrameSuccessCount);
    CHECK_EQ(0U, health.sampleFrameFailureCount);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK(!health.hasLastSampleTimestamp);
    CHECK_EQ(MAX31865State::Fault, health.state);

    fixture.scripted.clearFailures();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(fixture.scripted.device().enqueueSample(9000U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(9000U, sample.rawCode);
    CHECK_EQ(2U, sample.sampleCounter);
    health = fixture.driver.health();
    CHECK_EQ(2U, health.sampleFrameSuccessCount);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK(health.hasLastSampleTimestamp);
    CHECK_EQ(sample.readTimestampUs, health.lastSampleTimestampUs);
    return true;
}

bool lateOneShotIdleRestoreSuppressesOutputAndTimestamp()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8192U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);

    // With delayUs excluded from the millisecond clock, readSingle performs
    // eighteen deadline reads after its start timestamp through the final RTD
    // consumption check. Advancing 1 ms per clock read makes the next check --
    // the required idle-restore boundary -- reach this 19 ms deadline exactly.
    fixture.scripted.setDelayAdvancesTime(false);
    fixture.scripted.setNowMsAdvanceUs(1000U);
    MAX31865Sample sample{};
    memset(&sample, 0xA5, sizeof(sample));
    const MAX31865Sample before = sample;
    const MAX31865Health beforeHealth = fixture.driver.health();

    const MAX31865Status status = fixture.driver.readSingle(sample, 19U);
    CHECK_EQ(MAX31865Error::OperationTimeout, status.code);
    CHECK(memcmp(&sample, &before, sizeof(sample)) == 0);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(beforeHealth.sampleFrameSuccessCount + 1U,
             health.sampleFrameSuccessCount);
    CHECK_EQ(beforeHealth.droppedSampleCount + 1U,
             health.droppedSampleCount);
    CHECK_EQ(beforeHealth.operationTimeoutCount + 1U,
             health.operationTimeoutCount);
    CHECK_EQ(beforeHealth.trackedFailureCount + 1U,
             health.trackedFailureCount);
    CHECK_EQ(beforeHealth.hasLastSampleTimestamp,
             health.hasLastSampleTimestamp);
    CHECK_EQ(beforeHealth.lastSampleTimestampUs,
             health.lastSampleTimestampUs);
    CHECK_EQ(MAX31865State::Ready, health.state);
    CHECK(health.configurationKnown);
    CHECK_EQ(0U, static_cast<uint8_t>(
                     fixture.scripted.device().registerValue(
                         max31865_cmd::REG_CONFIG) &
                     max31865_cmd::CONFIG_BIAS));
    return true;
}

bool faultedFrameCommitsOnlyFrameAndFaultFields()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    const uint8_t faults = static_cast<uint8_t>(
        max31865_cmd::FAULT_HIGH_THRESHOLD |
        max31865_cmd::FAULT_REFIN_LOW);
    CHECK(fixture.scripted.device().enqueueSample(9000U, faults));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    MAX31865Sample sample{};
    const MAX31865Status status = fixture.driver.poll(sample);
    CHECK_EQ(MAX31865Error::DeviceFault, status.code);
    CHECK_EQ(faults, static_cast<uint8_t>(status.detail));
    CHECK_EQ(9000U, sample.rawCode);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_FRAME_VALID) != 0U);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_FAULT_STATUS) != 0U);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_DATA_VALID) == 0U);
    CHECK_EQ(faults, sample.faultStatus.raw);
    CHECK(sample.faultStatus.highThreshold);
    CHECK(sample.faultStatus.refinLow);
    CHECK_EQ(0U, sample.sampleCounter);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.sampleFrameFailureCount);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK_EQ(1U, health.faultObservationCount);
    CHECK_EQ(1U, health.thresholdFaultObservationCount);
    CHECK_EQ(1U, health.referenceFaultObservationCount);
    CHECK(health.hasLastFaultStatus);
    CHECK_EQ(faults, health.lastFaultStatus);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool immediateContinuousReadDoesNotRelatchConsumedElapsedSample()
{
    return checkLateElapsedCadence(true);
}

bool immediateReadMustRespectBothDeadlines()
{
    const MAX31865Filter filters[] = {MAX31865Filter::Hz60, MAX31865Filter::Hz50};
    for (const auto filter : filters)
    {
        ContinuousFixture fixture;
        CHECK(fixture.start(filter));
        const uint32_t first = filter == MAX31865Filter::Hz60 ? 55U : 66U;
        const uint32_t second = filter == MAX31865Filter::Hz60 ? 73U : 87U;
        MAX31865Sample sample{};

        // A read of old buffered data cannot accelerate the first conversion.
        fixture.scripted.device().forceReadySample(7900U);
        CHECK(fixture.driver.readSample(sample).ok());
        CHECK_EQ(7900U, sample.rawCode);
        CHECK(fixture.advanceTo(first));
        CHECK(fixture.checkGuarded());

        // An immediate read just before the first horizon consumes result 1.
        CHECK(fixture.driver.readSample(sample).ok());
        CHECK_EQ(8000U, sample.rawCode);
        CHECK(fixture.advanceTo(first + 1U));
        CHECK(fixture.checkGuarded());
        CHECK(fixture.advanceTo(second));
        CHECK(fixture.checkGuarded());
        CHECK(fixture.advanceTo(second + 1U));
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(8100U, sample.rawCode);
        CHECK_EQ(3U, sample.sampleCounter);
        CHECK(fixture.driver.stop(20U).ok());
    }
    return true;
}

bool boundedWaitCanReturnAnEqualButFreshCode()
{
    ContinuousFixture fixture;
    CHECK(fixture.start(MAX31865Filter::Hz60, 8100U));
    CHECK(fixture.advanceTo(73U));
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8100U, sample.rawCode);
    CHECK_EQ(2U, fixture.scripted.device().conversionCount());
    unsigned char before[sizeof(sample)];
    memcpy(before, &sample, sizeof(sample));
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.readSingle(sample, 5U).code);
    CHECK(memcmp(&sample, before, sizeof(sample)) == 0);
    CHECK(fixture.scripted.nowMs() - fixture.startMs <= 78U);
    CHECK(fixture.driver.readSingle(sample, 25U).ok());
    CHECK_EQ(92U, fixture.scripted.nowMs() - fixture.startMs);
    CHECK_EQ(3U, fixture.scripted.device().conversionCount());
    CHECK_EQ(8100U, sample.rawCode);
    CHECK_EQ(2U, sample.sampleCounter);
    CHECK(fixture.advanceTo(110U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(111U));
    CHECK(fixture.driver.readSingle(sample, 0U).ok());
    CHECK_EQ(3U, sample.sampleCounter);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool committedTimeoutUsesPostTransferGuard()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    CHECK(fixture.advanceTo(72U));
    auto &transport = fixture.scripted;
    const auto acks = transport.device().rtdReadAcknowledgeCount();
    transport.resetLog();
    CHECK(transport.addFailure(makeTimedSuccess(EventKind::Transfer, 2U, 1000U)));
    MAX31865Sample sample{};
    memset(&sample, 0xA5, sizeof(sample));
    unsigned char sentinel[sizeof(sample)];
    memcpy(sentinel, &sample, sizeof(sample));
    CHECK_EQ(MAX31865Error::OperationTimeout, fixture.driver.poll(sample, 1U).code);
    CHECK(memcmp(&sample, sentinel, sizeof(sample)) == 0);
    CHECK_EQ(2U, transport.matchingEventCount(EventKind::Transfer));
    for (size_t i = 0U; i < transport.eventCount(); ++i)
    {
        const auto &event = transport.event(i);
        if (event.kind == EventKind::Transfer)
        {
            CHECK_EQ(event.matchingOrdinal == 1U ? max31865_cmd::REG_FAULT_STATUS
                                                : max31865_cmd::REG_RTD_MSB,
                     event.tx[0]);
        }
    }
    CHECK_EQ(acks + 1U, transport.device().rtdReadAcknowledgeCount());
    CHECK_EQ(73U, transport.nowMs() - fixture.startMs);
    CHECK(!transport.busLocked());
    CHECK(!transport.device().chipSelected());
    const auto health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Converting, health.state);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK_EQ(1U, health.sampleFrameFailureCount);
    CHECK_EQ(0U, health.sampleFrameSuccessCount);
    CHECK(!health.hasLastSampleTimestamp);
    CHECK(fixture.advanceTo(74U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(91U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(92U));
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8200U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool preTransferFailurePreservesPendingResult()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    CHECK(fixture.advanceTo(73U));
    const auto acks = fixture.scripted.device().rtdReadAcknowledgeCount();
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::LockBus, 2U, MAX31865Error::BusLockTimeout)));
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::BusLockTimeout, fixture.driver.poll(sample).code);
    CHECK_EQ(acks, fixture.scripted.device().rtdReadAcknowledgeCount());
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8100U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool uncertainContinuousReadRequiresRecovery()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    CHECK(fixture.advanceTo(73U));
    auto &transport = fixture.scripted;
    const auto acks = transport.device().rtdReadAcknowledgeCount();
    transport.resetLog();
    // FAULT_STATUS succeeds. The RTD read reaches the device but the
    // transport cannot confirm completion to the driver.
    CHECK(transport.addFailure(makeFailure(
        EventKind::Transfer, 2U, MAX31865Error::SpiTransferFailed,
        FailureEffect::Applied)));
    MAX31865Sample sample{};
    sample.rawCode = 123U;
    CHECK_EQ(MAX31865Error::SpiTransferFailed, fixture.driver.poll(sample).code);
    CHECK_EQ(acks + 1U, transport.device().rtdReadAcknowledgeCount());
    const auto health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK_EQ(MAX31865DriverState::OFFLINE, health.driverState);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK_EQ(0U, health.sampleFrameSuccessCount);
    CHECK(!health.hasLastSampleTimestamp);
    CHECK_EQ(123U, sample.rawCode);

    CHECK(fixture.advanceTo(92U, true));
    const auto events = transport.eventCount();
    CHECK_EQ(MAX31865Error::ConfigurationUnknown,
             fixture.driver.poll(sample).code);
    CHECK_EQ(events, transport.eventCount());
    CHECK(fixture.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(!transport.device().conversionRunning());
    CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
    CHECK_EQ(123U, sample.rawCode);
    return true;
}

bool rejectedFramesStillConsumeAConversion()
{
    const MAX31865Error errors[] = {
        MAX31865Error::DeviceFault,
        MAX31865Error::SpiTransferFailed,
        MAX31865Error::ConversionOutOfRange};
    for (const auto error : errors)
    {
        ContinuousFixture fixture;
        CHECK(fixture.start());
        CHECK(fixture.advanceTo(73U));
        auto &device = fixture.scripted.device();
        if (error == MAX31865Error::ConversionOutOfRange)
        {
            device.forceReadySample(1U);
        }
        else
        {
            device.forceReadySample(8100U, max31865_cmd::FAULT_REFIN_LOW);
            if (error == MAX31865Error::SpiTransferFailed)
            {
                // FAULT_STATUS for readiness, RTD frame, then fault details.
                fixture.scripted.resetLog();
                CHECK(fixture.scripted.addFailure(makeFailure(
                    EventKind::Transfer, 3U, error)));
            }
        }
        const auto acks = device.rtdReadAcknowledgeCount();
        MAX31865Sample sample{};
        CHECK_EQ(error, fixture.driver.poll(sample).code);
        CHECK_EQ(acks + 1U, device.rtdReadAcknowledgeCount());
        CHECK_EQ(1U, fixture.driver.health().droppedSampleCount);
        CHECK(fixture.advanceTo(74U));
        CHECK(fixture.checkGuarded());
        CHECK(fixture.advanceTo(92U));
        // The next frame is new even if the previous fault remains latched.
        CHECK_EQ(error == MAX31865Error::ConversionOutOfRange
                     ? MAX31865Error::Ok : MAX31865Error::DeviceFault,
                 fixture.driver.poll(sample).code);
        CHECK_EQ(8200U, sample.rawCode);
        CHECK(fixture.driver.stop(20U).ok());
    }
    return true;
}

bool elapsedGuardSurvivesWrapAndRetiresWhileUnread()
{
    ContinuousFixture fixture;
    fixture.scripted.setTimeUs(static_cast<uint64_t>(UINT32_MAX - 86U) * 1000U);
    CHECK(fixture.start());
    CHECK(fixture.advanceTo(73U));
    CHECK(fixture.scripted.nowMs() > fixture.startMs);
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    CHECK(fixture.advanceTo(74U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(91U));
    CHECK(fixture.scripted.nowMs() < fixture.startMs);
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(92U, true));

    // Two quarter-range ticks put the former guard exactly half a range
    // behind now. The unread result must remain available, even after wraps.
    for (uint32_t step = 1U; step <= 74U; ++step)
    {
        fixture.scripted.advanceTimeMs(1U << 30U);
        fixture.driver.tick(fixture.scripted.nowMs());
        bool ready = false;
        CHECK(fixture.driver.dataReady(ready).ok());
        CHECK(ready);
    }
    CHECK_EQ(UINT32_MAX, fixture.driver.health().overrunCount);
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(2U, sample.sampleCounter);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool recoveryRollbackPreservesGuardAndRestartResetsTiming()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    CHECK(fixture.advanceTo(73U));
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::LockBus, 1U, MAX31865Error::InvalidState)));
    CHECK_EQ(MAX31865Error::InvalidState, fixture.driver.recover(100U).code);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(fixture.advanceTo(74U));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(92U));
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(8200U, sample.rawCode);
    CHECK(fixture.driver.stop(20U).ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    const uint32_t restart = fixture.scripted.nowMs();
    fixture.scripted.advanceTimeMs(55U);
    CHECK(fixture.checkGuarded());
    fixture.scripted.advanceTimeMs(1U);
    CHECK_EQ(restart + 56U, fixture.scripted.nowMs());
    CHECK(fixture.driver.poll(sample).ok());
    CHECK(fixture.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(!fixture.scripted.device().conversionRunning());
    fixture.scripted.advanceTimeMs(100U);
    CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
    return true;
}

template<MAX31865Filter filter>
bool lateD2EstimatesWithoutConversions()
{
    ContinuousFixture fixture;
    CHECK(fixture.start(filter));
    auto &device = fixture.scripted.device();
    CHECK(fixture.advanceTo(10U));
    device.setFaultInputs(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);

    // Software first sees D2 after the nominal 56/74/92 or 67/88 ms edges.
    // The device halted before it could complete even the first conversion.
    CHECK(fixture.advanceTo(100U));
    MAX31865FaultStatus fault{};
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.readFaultStatus(fault, 20U).code);
    CHECK(fault.overUnderVoltage);
    CHECK_EQ(0U, device.conversionCount());
    CHECK_EQ(0U, device.overwrittenConversionCount());
    const uint32_t estimate = filter == MAX31865Filter::Hz60 ? 2U : 1U;
    CHECK_EQ(estimate, fixture.driver.health().overrunCount);
    CHECK_EQ(1U, fixture.driver.health().faultObservationCount);

    // ADC updates resume, but reading the same latch is another observation.
    device.setFaultInputs(0U);
    CHECK(fixture.advanceTo(167U, true)); // One conversion at either filter.
    CHECK_EQ(1U, device.conversionCount());
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.readFaultStatus(fault, 20U).code);
    CHECK(fault.overUnderVoltage);
    CHECK_EQ(estimate, fixture.driver.health().overrunCount);
    CHECK_EQ(2U, fixture.driver.health().faultObservationCount);
    CHECK_EQ(2U, fixture.driver.health().voltageFaultObservationCount);

    CHECK_EQ(MAX31865Error::Busy, fixture.driver.clearFaults(20U).code);
    CHECK_EQ(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE, device.faultLatch());
    CHECK(fixture.driver.stop(20U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.driver.clearFaults(20U).ok());
    CHECK(!fixture.driver.health().hasLastFaultStatus);
    CHECK(fixture.driver.readFaultStatus(fault, 20U).ok());
    CHECK(!fault.any());
    return true;
}

template<MAX31865Filter filter>
bool explicitD2ObservationSuspendsElapsedAccounting()
{
    ContinuousFixture fixture;
    CHECK(fixture.start(filter));
    CHECK(fixture.advanceTo(filter == MAX31865Filter::Hz60 ? 73U : 87U));
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    auto &device = fixture.scripted.device();
    device.setFaultInputs(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    MAX31865FaultStatus fault{};
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.readFaultStatus(fault, 20U).code);
    CHECK(fault.overUnderVoltage);
    const uint32_t overruns = fixture.driver.health().overrunCount;
    const uint32_t clearMs = 200U;
    const uint32_t readyMs =
        clearMs + (filter == MAX31865Filter::Hz60 ? 56U : 67U);
    CHECK(fixture.advanceTo(clearMs, true));
    CHECK_EQ(overruns, fixture.driver.health().overrunCount);
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.poll(sample).code);

    // Simulate an explicit status read observing D2 clear. The first
    // readiness query must not start a second full wait.
    device.setFaultInputs(0U);
    device.setRegisterReadOverride(max31865_cmd::REG_FAULT_STATUS, 0U);
    CHECK(fixture.driver.readFaultStatus(fault, 20U).ok());
    CHECK(!fault.overUnderVoltage);
    CHECK(fixture.advanceTo(readyMs - 1U, true));
    // Repeated clear readings must leave the original deadline intact.
    device.setRegisterReadOverride(max31865_cmd::REG_FAULT_STATUS, 0U);
    CHECK(fixture.driver.readFaultStatus(fault, 20U).ok());
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(readyMs));
    device.setRegisterReadOverride(max31865_cmd::REG_FAULT_STATUS, 0U);
    bool ready = false;
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    CHECK_EQ(3U, device.conversionCount());
    CHECK_EQ(overruns, fixture.driver.health().overrunCount);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool lateD2ObservationPreservesPreHaltOverruns()
{
    const bool options[] = {false, true};
    for (bool immediate : options)
    {
        ContinuousFixture fixture;
        CHECK(fixture.start());
        CHECK(fixture.advanceTo(100U));
        auto &device = fixture.scripted.device();
        CHECK_EQ(3U, device.conversionCount());
        device.setFaultInputs(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        MAX31865FaultStatus fault{};
        MAX31865Sample sample{};
        const auto status = immediate ? fixture.driver.readSample(sample)
                                      : fixture.driver.readFaultStatus(fault, 20U);
        CHECK_EQ(MAX31865Error::DeviceFault, status.code);
        // The 56, 74 and 92 ms deadlines elapsed before the first observation.
        CHECK_EQ(2U, fixture.driver.health().overrunCount);
        CHECK(fixture.advanceTo(200U, true));
        CHECK_EQ(2U, fixture.driver.health().overrunCount);
        CHECK(fixture.driver.stop(20U).ok());
    }
    return true;
}

bool d2BookkeepingHonorsTheStatusReadDeadline()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    auto &transport = fixture.scripted;
    MAX31865FaultStatus fault{};
    // Measure the normal frame so only the extra clock read on D2 is late.
    const uint32_t before = transport.nowMsCallCount();
    CHECK(fixture.driver.readFaultStatus(fault, 5U).ok());
    const uint32_t frameCalls = transport.nowMsCallCount() - before;
    transport.device().setFaultInputs(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    transport.setNowMsAdvanceUsOnCall(
        transport.nowMsCallCount() + frameCalls + 1U, 5000U);
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.readFaultStatus(fault, 5U).code);
    CHECK(!fault.any());
    const auto health = fixture.driver.health();
    CHECK_EQ(1U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.faultObservationCount);
    CHECK_EQ(1U, health.voltageFaultObservationCount);
    CHECK(fixture.advanceTo(100U, true));
    CHECK_EQ(0U, fixture.driver.health().overrunCount);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool d2ReadinessIncludesTimeSpentWaitingForTheBus()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    CHECK(fixture.advanceTo(73U));
    auto &transport = fixture.scripted;
    transport.device().setFaultInputs(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    transport.resetLog();
    CHECK(transport.addFailure(makeTimedSuccess(EventKind::LockBus, 1U, 1000U)));
    bool ready = true;
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.dataReady(ready).code);
    CHECK(ready); // Output is preserved on failure.
    CHECK_EQ(74U, transport.nowMs() - fixture.startMs);
    CHECK_EQ(1U, fixture.driver.health().overrunCount);
    CHECK(fixture.advanceTo(200U, true));
    CHECK_EQ(1U, fixture.driver.health().overrunCount);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool consumedD2FrameCannotHideHaltOrResume()
{
    ContinuousFixture fixture;
    CHECK(fixture.start());
    auto &device = fixture.scripted.device();
    device.setFaultInputs(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.readSample(sample).code);
    CHECK(sample.faultStatus.overUnderVoltage);
    CHECK(fixture.advanceTo(100U, true));
    CHECK_EQ(0U, fixture.driver.health().overrunCount);
    device.setFaultInputs(0U);
    bool ready = false;
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.dataReady(ready).code);
    CHECK(!ready);
    // The model keeps its voltage latch. Override individual status reads
    // to model observing a clear without altering the public clear contract.
    device.setRegisterReadOverride(max31865_cmd::REG_FAULT_STATUS, 0U);
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(!ready);
    CHECK(fixture.advanceTo(155U, true));
    CHECK(fixture.checkGuarded());
    CHECK(fixture.advanceTo(156U, true));
    device.setRegisterReadOverride(max31865_cmd::REG_FAULT_STATUS, 0U);
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    CHECK_EQ(1U, device.conversionCount());
    CHECK_EQ(0U, fixture.driver.health().overrunCount);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool d2HaltsNoDrdyOneShotUntilClearAndFreshHorizon()
{
    DriverFixture fixture(false);
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(9000U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.device().setFaultInputs(
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);

    bool ready = true;
    const MAX31865Status readyStatus = fixture.driver.dataReady(ready);
    CHECK_EQ(MAX31865Error::DeviceFault, readyStatus.code);
    CHECK_EQ(max31865_cmd::FAULT_OVER_UNDER_VOLTAGE,
             static_cast<uint8_t>(readyStatus.detail));
    CHECK(ready); // output is transactional on failure
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK_EQ(0U, fixture.scripted.device().conversionCount());

    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.stop(20U).code);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK_EQ(0U, fixture.scripted.device().conversionCount());

    fixture.scripted.device().setFaultInputs(0U);
    const uint64_t stopStartedUs = fixture.scripted.timeUs();
    CHECK(fixture.driver.stop(100U).ok());
    CHECK(fixture.scripted.timeUs() - stopStartedUs >=
          static_cast<uint64_t>(
              max31865_cmd::SINGLE_CONVERSION_60HZ_MS) * 1000ULL);
    CHECK_EQ(1U, fixture.scripted.device().conversionCount());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(!fixture.scripted.device().oneShotActive());
    CHECK_EQ(0U, static_cast<uint8_t>(
                     fixture.scripted.device().registerValue(
                         max31865_cmd::REG_CONFIG) &
                     (max31865_cmd::CONFIG_BIAS |
                      max31865_cmd::CONFIG_AUTO |
                      max31865_cmd::CONFIG_ONE_SHOT)));
    fixture.scripted.advanceTimeMs(100U);
    CHECK_EQ(1U, fixture.scripted.device().conversionCount());
    return true;
}

bool d2HaltsWiredOneShotButStopRemainsRecoverable()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(9100U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.device().setFaultInputs(
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);

    bool ready = false;
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.dataReady(ready).code);
    CHECK(!ready);
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.stop(20U).code);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());

    fixture.scripted.device().setFaultInputs(0U);
    const uint64_t stopStartedUs = fixture.scripted.timeUs();
    CHECK(fixture.driver.stop(100U).ok());
    CHECK(fixture.scripted.timeUs() - stopStartedUs >=
          static_cast<uint64_t>(
              max31865_cmd::SINGLE_CONVERSION_60HZ_MS) * 1000ULL);
    CHECK_EQ(1U, fixture.scripted.device().conversionCount());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(!fixture.scripted.device().dataReady());
    return true;
}

bool noWriteFrames(const ScriptedMax31865Transport &scripted)
{
    for (size_t i = 0U; i < scripted.eventCount(); ++i)
    {
        const TransportEvent &event = scripted.event(i);
        if (event.kind == EventKind::Transfer)
        {
            CHECK_EQ(0U, event.tx[0] & 0x80U);
        }
    }
    return true;
}

bool resetDuringOneShot(DriverFixture &fixture, uint32_t elapsedMs = 70U)
{
    auto &device = fixture.scripted.device();
    fixture.scripted.resetLog();
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    CHECK(device.oneShotActive());
    device.powerOnReset();
    fixture.scripted.advanceTimeMs(elapsedMs);
    CHECK(!device.conversionRunning());
    bool high = false;
    CHECK(device.readDrdy(high).ok());
    CHECK(high);
    CHECK_EQ(0x00U, device.registerValue(0x07U));
    fixture.scripted.resetLog();
    return true;
}

bool recoverWithoutWaiting(DriverFixture &fixture)
{
    auto &scripted = fixture.scripted;
    scripted.resetLog();
    const uint64_t startUs = scripted.timeUs();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(scripted.timeUs() - startUs < 5000U);
    CHECK_EQ(0U, scripted.matchingEventCount(EventKind::SleepMs));
    CHECK_EQ(0U, scripted.matchingEventCount(EventKind::ReadDrdy));
    CHECK_EQ(0U, scripted.device().rtdReadAcknowledgeCount());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.driver.health().configurationKnown);
    CHECK(!scripted.device().conversionRunning());
    CHECK(!scripted.device().dataReady());
    return true;
}

bool recoveryPreservedCounters(
    const MAX31865Health &before, const MAX31865Health &after)
{
    CHECK_EQ(before.trackedSuccessCount + 1U, after.trackedSuccessCount);
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(before.sampleFrameAttemptCount, after.sampleFrameAttemptCount);
    CHECK_EQ(before.sampleFrameSuccessCount, after.sampleFrameSuccessCount);
    CHECK_EQ(before.sampleFrameFailureCount, after.sampleFrameFailureCount);
    CHECK_EQ(before.noDataCount, after.noDataCount);
    CHECK_EQ(before.droppedSampleCount, after.droppedSampleCount);
    CHECK_EQ(before.overrunCount, after.overrunCount);
    CHECK_EQ(before.busLockTimeoutCount, after.busLockTimeoutCount);
    CHECK_EQ(before.busLockFailureCount, after.busLockFailureCount);
    CHECK_EQ(before.spiTransferFailureCount, after.spiTransferFailureCount);
    CHECK_EQ(before.chipSelectFailureCount, after.chipSelectFailureCount);
    CHECK_EQ(before.gpioFailureCount, after.gpioFailureCount);
    CHECK_EQ(before.drdyTimeoutCount, after.drdyTimeoutCount);
    CHECK_EQ(before.operationTimeoutCount, after.operationTimeoutCount);
    CHECK_EQ(before.faultObservationCount, after.faultObservationCount);
    CHECK_EQ(before.thresholdFaultObservationCount,
             after.thresholdFaultObservationCount);
    CHECK_EQ(before.referenceFaultObservationCount,
             after.referenceFaultObservationCount);
    CHECK_EQ(before.voltageFaultObservationCount,
             after.voltageFaultObservationCount);
    CHECK(after.hasLastSampleTimestamp);
    CHECK_EQ(before.lastSampleTimestampUs, after.lastSampleTimestampUs);
    return true;
}

template<bool custom>
bool recoverLostWiredOneShot()
{
    DriverFixture fixture(true);
    auto &device = fixture.scripted.device();
    if (custom)
    {
        auto &config = fixture.config.initialDeviceConfig;
        config.filter = MAX31865Filter::Hz50;
        config.wireMode = MAX31865WireMode::ThreeWire;
        config.biasEnabled = true;
        config.thresholds.highCode = 0x1234U;
        config.thresholds.lowCode = 0x0456U;
    }
    CHECK(fixture.begin().ok());
    CHECK(device.enqueueSample(4000U));
    MAX31865Sample sample{};
    fixture.scripted.resetLog();
    CHECK(fixture.driver.readOneShot(sample, 100U).ok());
    CHECK_EQ(4000U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    const uint32_t previousCount = sample.sampleCounter;
    uint8_t previous[sizeof(sample)];
    memcpy(previous, &sample, sizeof(sample));

    CHECK(resetDuringOneShot(fixture));
    CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
    CHECK(memcmp(previous, &sample, sizeof(sample)) == 0);
    CHECK_EQ(MAX31865Error::DrdyTimeout,
             fixture.driver.readSingle(sample, 10U).code);
    CHECK(memcmp(previous, &sample, sizeof(sample)) == 0);
    fixture.scripted.resetLog();
    // Too short for the end of the wait, so nothing is written.
    CHECK_EQ(MAX31865Error::OperationTimeout, fixture.driver.stop(20U).code);
    CHECK(noWriteFrames(fixture.scripted));
    const MAX31865Health before = fixture.driver.health();
    CHECK_EQ(MAX31865State::Converting, before.state);
    CHECK(before.configurationKnown);

    CHECK(recoverWithoutWaiting(fixture));
    CHECK(recoveryPreservedCounters(before, fixture.driver.health()));
    CHECK_EQ(custom ? 0x91U : 0x00U, device.registerValue(0x00U));
    CHECK_EQ(custom ? 0x24U : 0xFFU, device.registerValue(0x03U));
    CHECK_EQ(custom ? 0x68U : 0xFEU, device.registerValue(0x04U));
    CHECK_EQ(custom ? 0x08U : 0x00U, device.registerValue(0x05U));
    CHECK_EQ(custom ? 0xACU : 0x00U, device.registerValue(0x06U));
    bool ready = true;
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(!ready);
    CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
    CHECK(memcmp(previous, &sample, sizeof(sample)) == 0);
    CHECK(device.enqueueSample(4200U));
    fixture.scripted.resetLog();
    CHECK(fixture.driver.readOneShot(sample, 100U).ok());
    CHECK_EQ(4200U, sample.rawCode);
    CHECK_EQ(previousCount + 1U, sample.sampleCounter);
    return true;
}

bool recoverBeforeConversionMaximumIgnoresUndefinedThresholdBits()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(resetDuringOneShot(fixture, 0U));
    fixture.scripted.device().setRegisterReadOverride(0x04U, 0xFEU);
    fixture.scripted.device().setAlternatingRegisterReadOverride(
        0x06U, 0x01U, 0x00U);
    CHECK(recoverWithoutWaiting(fixture));
    return true;
}

bool recoveryRequiresCompletePowerOnImage()
{
    // Include CONFIG command bits that ordinary persistent verification masks.
    const uint8_t mismatches[][2] = {
        {0x00U, 0x80U}, {0x00U, 0x40U}, {0x00U, 0x20U}, {0x00U, 0x10U},
        {0x00U, 0x08U}, {0x00U, 0x04U}, {0x00U, 0x02U}, {0x00U, 0x01U},
        {0x03U, 0xFEU}, {0x04U, 0xFDU}, {0x05U, 0x01U}, {0x06U, 0x02U}};
    for (const auto &mismatch : mismatches)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(resetDuringOneShot(fixture));
        fixture.scripted.device().setRegisterReadOverride(
            mismatch[0], mismatch[1]);
        CHECK_EQ(MAX31865Error::OperationTimeout,
                 fixture.driver.recover(20U).code);
        CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
        CHECK(noWriteFrames(fixture.scripted));
    }
    return true;
}

template<bool resetBeforeTrigger>
bool recoveryRetainsRunningOneShot()
{
    DriverFixture fixture;
    auto &device = fixture.scripted.device();
    if (resetBeforeTrigger)
    {
        fixture.config.initialDeviceConfig.thresholds.highCode = 0x1234U;
        fixture.config.initialDeviceConfig.thresholds.lowCode = 0x0456U;
    }
    CHECK(fixture.begin().ok());
    if (resetBeforeTrigger)
    {
        device.powerOnReset();
    }
    CHECK(device.enqueueSample(4100U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    CHECK_EQ(0xA0U, device.registerValue(0x00U));
    if (resetBeforeTrigger)
    {
        CHECK_EQ(0xFFU, device.registerValue(0x03U));
        CHECK_EQ(0x00U, device.registerValue(0x05U));
        // Even if D5 has self-cleared, VBIAS still belongs to this conversion.
        device.setRegisterReadOverride(0x00U, 0x80U);
    }
    fixture.scripted.resetLog();
    CHECK_EQ(MAX31865Error::OperationTimeout, fixture.driver.recover(20U).code);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(device.oneShotActive());
    CHECK(noWriteFrames(fixture.scripted));
    fixture.scripted.advanceTimeMs(55U);
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(4100U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    return true;
}

bool singleBadConfigReadKeepsRunningOneShot()
{
    DriverFixture fixture;
    auto &scripted = fixture.scripted;
    auto &device = scripted.device();
    CHECK(fixture.begin().ok());
    CHECK(device.enqueueSample(4100U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    device.setRegisterReadOverride(0x00U, 0x00U);
    scripted.resetLog();
    CHECK_EQ(MAX31865Error::OperationTimeout, fixture.driver.recover(20U).code);
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(device.oneShotActive());
    CHECK(noWriteFrames(scripted));

    scripted.advanceTimeMs(55U);
    MAX31865Sample sample{};
    CHECK(fixture.driver.poll(sample).ok());
    CHECK_EQ(4100U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    return true;
}

bool recoveryWaitsForD2HaltedOneShot()
{
    DriverFixture fixture;
    auto &device = fixture.scripted.device();
    CHECK(fixture.begin().ok());
    CHECK(device.enqueueSample(4100U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    device.setFaultInputs(0x04U);
    fixture.scripted.advanceTimeMs(70U);
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.recover(20U).code);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK(device.oneShotActive());
    CHECK_EQ(0U, device.conversionCount());
    device.setFaultInputs(0U);
    fixture.scripted.resetLog();
    const uint64_t startUs = fixture.scripted.timeUs();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(fixture.scripted.timeUs() - startUs >= 55000U);
    CHECK_EQ(1U, device.conversionCount());
    CHECK(!device.dataReady());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK_EQ(0U, fixture.driver.health().sampleFrameAttemptCount);
    return true;
}

bool singleBadConfigReadCannotLeakResumedResult()
{
    DriverFixture fixture;
    auto &scripted = fixture.scripted;
    auto &device = scripted.device();
    CHECK(fixture.begin().ok());
    CHECK(device.enqueueSample(4100U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    device.setFaultInputs(0x04U);
    scripted.advanceTimeMs(70U);
    scripted.resetLog();
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.recover(20U).code);
    CHECK_EQ(5U, scripted.matchingEventCount(EventKind::Transfer));
    CHECK_EQ(0x80U, device.registerValue(0x00U));
    CHECK(device.oneShotActive());

    device.setFaultInputs(0x00U);
    device.setRegisterReadOverride(0x00U, 0x00U);
    scripted.resetLog();
    const uint64_t startUs = scripted.timeUs();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(scripted.timeUs() - startUs >= 55000U);
    CHECK(!device.conversionRunning());
    CHECK(!device.dataReady());
    CHECK_EQ(0U, fixture.driver.health().sampleFrameAttemptCount);

    // Let any undiscarded result arrive between the RTD flush and the trigger.
    CHECK(device.enqueueSample(4200U));
    scripted.resetLog();
    CHECK(scripted.addFailure(makeTimedSuccess(
        EventKind::LockBus, 4U, 60000U)));
    MAX31865Sample sample{};
    CHECK(fixture.driver.readOneShot(sample, 250U).ok());
    CHECK_EQ(4200U, sample.rawCode);
    CHECK_EQ(1U, sample.sampleCounter);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_DATA_VALID) != 0U);
    return true;
}

bool recoveryAfterResetAllowsD2ToReassert()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(resetDuringOneShot(fixture));
    fixture.scripted.device().setFaultInputs(0x04U);
    CHECK(recoverWithoutWaiting(fixture));
    CHECK_EQ(0x04U, fixture.scripted.device().faultLatch());
    fixture.scripted.resetLog();
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.triggerSingleConversion(100U).code);
    CHECK(!fixture.scripted.device().conversionRunning());
    return true;
}

bool stuckSpiResponseCannotProveReset()
{
    DriverFixture fixture;
    static int stuckByte;
    stuckByte = -1;
    fixture.config.transport.transfer = [](
        void *user, const uint8_t *tx, uint8_t *rx, size_t length,
        uint32_t timeoutMs) {
        if (stuckByte >= 0)
        {
            memset(rx, stuckByte, length); // Drop writes as well.
            return MAX31865Status::Ok();
        }
        return static_cast<ScriptedMax31865Transport *>(user)->transfer(
            tx, rx, length, timeoutMs);
    };
    CHECK(fixture.begin().ok());
    CHECK(resetDuringOneShot(fixture));
    const uint8_t responses[] = {0x00U, 0xFFU};
    for (uint8_t response : responses)
    {
        stuckByte = response;
        fixture.scripted.resetLog();
        const uint64_t startUs = fixture.scripted.timeUs();
        const MAX31865Status status = fixture.driver.recover(20U);
        CHECK_EQ(response == 0x00U ? MAX31865Error::OperationTimeout
                                  : MAX31865Error::RegisterVerifyFailed,
                 status.code);
        CHECK(fixture.scripted.timeUs() - startUs <= 20000U);
        CHECK(fixture.driver.state() != MAX31865State::Ready);
        CHECK_EQ(0U, fixture.driver.health().sampleFrameAttemptCount);
    }
    stuckByte = -1;
    CHECK(recoverWithoutWaiting(fixture));
    return true;
}

bool checkRetryAfterImageReadFailure(DriverFixture &fixture)
{
    CHECK(noWriteFrames(fixture.scripted));
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
    CHECK(fixture.driver.health().configurationKnown);
    // Only an armed one-shot blocks immediate reads in Converting.
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::InvalidState, fixture.driver.readSample(sample).code);
    CHECK(recoverWithoutWaiting(fixture));
    return true;
}

bool secondResetImageMustAlsoMatch()
{
    const uint8_t mismatches[][2] = {{0x00U, 0x80U}, {0x06U, 0x02U}};
    for (const auto &mismatch : mismatches)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(resetDuringOneShot(fixture, 0U));
        fixture.scripted.device().setRegisterReadOverride(
            mismatch[0], mismatch[1], 2U);
        CHECK_EQ(MAX31865Error::OperationTimeout,
                 fixture.driver.recover(20U).code);
        CHECK_EQ(4U, fixture.scripted.matchingEventCount(EventKind::Transfer));
        CHECK(checkRetryAfterImageReadFailure(fixture));
        CHECK_EQ(13U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }
    return true;
}

bool failedResetImageReadKeepsArm()
{
    for (uint32_t frame = 1U; frame <= 4U; ++frame)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(resetDuringOneShot(fixture));
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer, frame, MAX31865Error::SpiTransferFailed)));
        CHECK_EQ(MAX31865Error::SpiTransferFailed,
                 fixture.driver.recover(100U).code);
        CHECK(checkRetryAfterImageReadFailure(fixture));
    }
    return true;
}

template<bool lockTimeout>
bool failedRecoveryAfterResetCannotRestoreArm()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(resetDuringOneShot(fixture));
    if (lockTimeout)
    {
        // Synchronization and both complete images take locks 1 through 5.
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus, 6U, MAX31865Error::BusLockTimeout)));
        CHECK_EQ(MAX31865Error::BusLockTimeout,
                 fixture.driver.recover(100U).code);
        CHECK(noWriteFrames(fixture.scripted));
    }
    else
    {
        // The third threshold read verifies the reapplied image.
        fixture.scripted.device().setRegisterReadOverride(0x03U, 0xFEU, 3U);
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.recover(100U).code);
    }
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK(!fixture.driver.health().configurationKnown);
    CHECK(recoverWithoutWaiting(fixture));
    // A disarmed retry takes the normal nine frames without another image check.
    CHECK_EQ(9U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    return true;
}

bool resetImageReadSharesRecoveryDeadline()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(resetDuringOneShot(fixture, 0U));
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::Transfer, 2U, 20000U)));
    CHECK_EQ(MAX31865Error::OperationTimeout, fixture.driver.recover(20U).code);
    CHECK_EQ(2U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK(checkRetryAfterImageReadFailure(fixture));
    return true;
}

bool secondResetImageUsesRemainingDeadline()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(resetDuringOneShot(fixture, 0U));
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::Transfer, 2U, 8000U)));
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::Transfer, 4U, 12000U)));
    CHECK_EQ(MAX31865Error::OperationTimeout, fixture.driver.recover(20U).code);
    CHECK_EQ(4U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK(checkRetryAfterImageReadFailure(fixture));
    return true;
}

bool recoverySkipsResetCheckWithoutDrdyOrCertainCommand()
{
    const bool wired[] = {false, true};
    for (bool hasDrdy : wired)
    {
        DriverFixture fixture(hasDrdy);
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        if (hasDrdy)
        {
            // Leave too little cleanup time to resolve the uncertain D5 write.
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::Transfer, 4U, MAX31865Error::SpiTransferFailed)));
            CHECK_EQ(MAX31865Error::RestoreFailed,
                     fixture.driver.triggerSingleConversion(20U).code);
        }
        else
        {
            CHECK(fixture.scripted.device().enqueueSample(4100U));
            CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        }
        fixture.scripted.advanceTimeMs(70U);
        fixture.scripted.resetLog();
        CHECK(fixture.driver.recover(100U).ok());
        const uint8_t frames[] = {
            0x07U, 0x01U, 0x80U, 0x00U, 0x00U, 0x80U,
            0x80U, 0x83U, 0x80U, 0x00U, 0x03U, 0x80U};
        size_t frame = 0U;
        for (size_t i = 0U; i < fixture.scripted.eventCount(); ++i)
        {
            const auto &event = fixture.scripted.event(i);
            if (event.kind == EventKind::Transfer)
            {
                if (hasDrdy && frame == 1U)
                {
                    ++frame; // High DRDY on the uncertain path skips RTD.
                }
                CHECK(frame < sizeof(frames));
                CHECK_EQ(frames[frame], event.tx[0]);
                ++frame;
            }
        }
        CHECK_EQ(sizeof(frames), frame);
    }
    return true;
}

bool d2ObservationKeepsNoDrdyContinuousOverrunsHalted()
{
    DriverFixture fixture(false);
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    const uint32_t startMs = fixture.scripted.nowMs();
    fixture.scripted.device().setFaultInputs(
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    fixture.driver.tick(fixture.scripted.nowMs());

    bool ready = false;
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.dataReady(ready).code);
    const uint32_t before = fixture.driver.health().overrunCount;
    fixture.driver.tick(startMs + 1000000U);
    CHECK_EQ(before, fixture.driver.health().overrunCount);

    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.readSample(sample).code);
    CHECK((sample.flags & MAX31865_SAMPLE_FLAG_FRAME_VALID) != 0U);
    CHECK(sample.faultStatus.overUnderVoltage);
    fixture.driver.tick(startMs + 2000000U);
    CHECK_EQ(before, fixture.driver.health().overrunCount);

    CHECK(fixture.driver.stop(20U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    return true;
}

bool faultBitObservationSurvivesFaultStatusTransferFailure()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(
        9000U, max31865_cmd::FAULT_HIGH_THRESHOLD));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        2U,
        MAX31865Error::SpiTransferFailed)));

    MAX31865Sample output{};
    memset(&output, 0xA5, sizeof(output));
    const MAX31865Sample before = output;
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.poll(output).code);
    CHECK(memcmp(&output, &before, sizeof(output)) == 0);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.faultObservationCount);
    CHECK_EQ(0U, health.thresholdFaultObservationCount);
    CHECK(!health.hasLastFaultStatus);
    CHECK_EQ(1U, health.sampleFrameFailureCount);
    CHECK_EQ(1U, health.droppedSampleCount);
    CHECK_EQ(MAX31865State::Ready, health.state);
    return true;
}

bool uncertainOneShotTransferFailureWithHighDrdyCanRecover()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        4U,
        MAX31865Error::SpiTransferFailed)));
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.triggerSingleConversion(100U).code);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK(!fixture.scripted.device().oneShotActive());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    fixture.scripted.clearFailures();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(!fixture.scripted.device().dataReady());
    CHECK(!fixture.scripted.device().conversionRunning());
    return true;
}

bool oneShotStartsAtTheLateChipSelectEdge()
{
    // The chip starts a one-shot when CS goes high. If that edge fails, the
    // command waits in the chip, and so does the conversion time.
    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        for (const uint32_t ordinal : {4U, 5U})
        {
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::ChipSelectDeassert, ordinal,
                MAX31865Error::ChipSelectFailed)));
        }
        CHECK_EQ(MAX31865Error::RestoreFailed,
                 fixture.driver.triggerSingleConversion(100U).code);
        CHECK(fixture.scripted.device().chipSelected());
        CHECK(!fixture.scripted.device().oneShotActive());
        fixture.scripted.advanceTimeMs(200U);
        fixture.scripted.resetLog();
        const uint64_t edgeUs = fixture.scripted.timeUs();
        CHECK(fixture.driver.recover(100U).ok());
        CHECK(fixture.scripted.timeUs() - edgeUs >= 55000U);
        CHECK(!fixture.scripted.device().conversionRunning());
        CHECK_EQ(1U, fixture.scripted.device().conversionCount());
    }
    return true;
}

bool unreportedChipRestartInContinuousModeGivesNoValue()
{
    // Nothing in the chip shows a restart. Without DRDY the frame 0000h starts
    // a comparison of the settings. With DRDY no frame is read.
    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.device().powerOnReset();
        MAX31865Sample sample{};
        for (uint8_t round = 0U; round < 5U; ++round)
        {
            fixture.scripted.advanceTimeMs(60U);
            CHECK_EQ(hasDrdy
                         ? (round == 0U ? MAX31865Error::NoData
                                        : MAX31865Error::DrdyTimeout)
                         : (round == 0U ? MAX31865Error::RegisterVerifyFailed
                                        : MAX31865Error::ConfigurationUnknown),
                     fixture.driver.poll(sample).code);
            CHECK_EQ(hasDrdy ? MAX31865State::Converting
                             : MAX31865State::Fault,
                     fixture.driver.state());
        }
        CHECK_EQ(0U, sample.sampleCounter);
        CHECK(fixture.driver.invalidateDeviceState().ok());
        CHECK(fixture.driver.recover(100U).ok());
        CHECK(fixture.scripted.device().enqueueSample(8192U));
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(60U);
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(8192U, sample.rawCode);
    }
    return true;
}

bool missingChipEndsTheTrust()
{
    // A line that nobody drives reads high or low. Each call must notice it
    // with its first result. A high line also shows in the fault status.
    enum Call : uint8_t { Poll, OneShot, LostOneShot, FaultStatus, Start };
    for (const uint8_t idle : {uint8_t{0xFFU}, uint8_t{0x00U}})
    {
        for (const bool hasDrdy : {false, true})
        {
            for (const Call call : {Poll, OneShot, LostOneShot, FaultStatus, Start})
            {
                if (idle == 0x00U &&
                    (call == FaultStatus || call == Start ||
                     (call == OneShot && hasDrdy)))
                {
                    // Zeros look like "no fault". A start that nobody hears
                    // gives no low DRDY, so that wait ends with DrdyTimeout.
                    continue;
                }
                DriverFixture fixture(hasDrdy);
                fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
                CHECK(fixture.begin().ok());
                if (call == Poll)
                {
                    CHECK(fixture.driver.startContinuous(100U).ok());
                }
                if (call == LostOneShot)
                {
                    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
                }
                fixture.scripted.advanceTimeMs(60U);
                fixture.scripted.device().disconnectAfterFrames(0U, idle);
                fixture.scripted.resetLog();
                MAX31865Sample sample{};
                sample.sampleCounter = 77U;
                MAX31865FaultStatus fault{};
                const MAX31865Status status =
                    call == Poll ? fixture.driver.poll(sample)
                    : call == OneShot ? fixture.driver.readOneShot(sample, 200U)
                    : call == LostOneShot
                    ? fixture.driver.readSingle(sample, 200U)
                    : call == FaultStatus
                    ? fixture.driver.readFaultStatus(fault, 100U)
                    : fixture.driver.startContinuous(100U);
                CHECK_EQ(MAX31865Error::RegisterVerifyFailed, status.code);
                // CONFIG as it was read.
                CHECK(call == Start || status.detail == idle);
                const MAX31865Health health = fixture.driver.health();
                CHECK_EQ(MAX31865State::Fault, health.state);
                CHECK_EQ(MAX31865DriverState::OFFLINE, health.driverState);
                CHECK(!health.configurationKnown);
                CHECK_EQ(77U, sample.sampleCounter);
                CHECK(!fault.any());
                CHECK(idle != 0x00U || health.droppedSampleCount == 1U);
                CHECK_EQ(0U, health.sampleFrameSuccessCount);

                // The missing chip lets no call end in Ready.
                CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                         fixture.driver.recover(200U).code);
                CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
                CHECK_EQ(MAX31865Error::ConfigurationUnknown,
                         fixture.driver.stop(100U).code);
                fixture.scripted.device().reconnect();
                CHECK(fixture.driver.recover(200U).ok());
                CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
                CHECK(fixture.scripted.device().enqueueSample(4200U));
                CHECK(fixture.driver.readOneShot(sample, 200U).ok());
                CHECK_EQ(4200U, sample.rawCode);
            }
        }
    }
    return true;
}

bool restartWithoutDrdyEndsTheTrust()
{
    // The last curve gives -128 degrees for code 0, so the frame of a restarted
    // chip would pass as a value.
    for (uint8_t mode = 0U; mode < 6U; ++mode)
    {
        const bool continuous = (mode & 1U) != 0U;
        DriverFixture fixture(false);
        if (mode < 2U)
        {
            fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
        }
        else if (mode >= 4U)
        {
            fixture.config.rtd.referenceResistorOhms = 10000.0F;
            fixture.config.rtd.nominalResistanceOhms = 5000.0F;
            fixture.config.rtd.coefficients = {0.0078125F, 0.0F, 0.0F};
            fixture.config.rtd.minimumTemperatureC = -128.0F;
            fixture.config.rtd.maximumTemperatureC = 100.0F;
        }
        CHECK(fixture.begin().ok());
        CHECK((continuous
                   ? fixture.driver.startContinuous(100U)
                   : fixture.driver.triggerSingleConversion(100U)).ok());
        fixture.scripted.advanceTimeMs(20U);
        fixture.scripted.device().powerOnReset();
        fixture.scripted.advanceTimeMs(60U);

        // An error of the comparison itself says nothing about the settings.
        MAX31865Sample sample{};
        if (continuous)
        {
            fixture.scripted.resetLog();
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::LockBus, 3U, MAX31865Error::BusLockTimeout)));
            CHECK_EQ(MAX31865Error::BusLockTimeout,
                     fixture.driver.poll(sample).code);
            CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
            CHECK(fixture.driver.health().configurationKnown);
            CHECK_EQ(1U, fixture.driver.health().droppedSampleCount);
            CHECK_EQ(1U, fixture.driver.health().sampleFrameFailureCount);
            CHECK_EQ(0U, fixture.driver.health().faultObservationCount);
            // The result is used up, the next one needs its time.
            CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
            fixture.scripted.advanceTimeMs(60U);
        }
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.poll(sample).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK_EQ(0U, sample.flags);
        CHECK(!fixture.driver.readOneShot(sample, 200U).ok());
        CHECK(fixture.driver.recover(200U).ok());

        // stop() throws the result of a one-shot away, but looks at it.
        // recover() restores the settings at once.
        for (const bool stopped : {true, false})
        {
            CHECK(fixture.driver.triggerSingleConversion(100U).ok());
            fixture.scripted.device().powerOnReset();
            fixture.scripted.advanceTimeMs(60U);
            if (stopped && mode < 2U)
            {
                CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                         fixture.driver.stop(100U).code);
                CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
            }
            CHECK(fixture.driver.recover(100U).ok());
            CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        }
    }
    return true;
}

uint8_t gZeroFrames = 0U;

// The model marks code 0 as a low-threshold fault. This gives a plain zero.
MAX31865Status zeroRtdTransfer(
    void *user, const uint8_t *tx, uint8_t *rx, size_t length,
    uint32_t timeoutMs)
{
    const MAX31865Status status =
        static_cast<ScriptedMax31865Transport *>(user)->transfer(
            tx, rx, length, timeoutMs);
    if (tx[0] == max31865_cmd::REG_RTD_MSB && gZeroFrames != 0U)
    {
        --gZeroFrames;
        memset(rx, 0, length);
    }
    return status;
}

bool restartWithVoltageFaultEndsTheTrust()
{
    // The latched fault sets D0, so the frame of the restarted chip is 0001h.
    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(20U);
        fixture.scripted.device().powerOnReset();
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        fixture.scripted.advanceTimeMs(100U);
        MAX31865Sample sample{};
        // This call reads no result.
        CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.poll(sample).code);
        CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
        const uint32_t faults = fixture.driver.health().faultObservationCount;
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.readSample(sample).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK_EQ(0U, sample.flags);
        CHECK_EQ(faults + 1U, fixture.driver.health().faultObservationCount);
        CHECK_EQ(1U, fixture.driver.health().droppedSampleCount);
        fixture.scripted.device().setFaultInputs(0U);
        CHECK(fixture.driver.recover(200U).ok());
    }

    // The same frame after a DrdyTimeout is no proof for stop().
    for (const bool withRead : {false, true})
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.device().powerOnReset();
        fixture.scripted.advanceTimeMs(80U);
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        if (withRead)
        {
            CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                     fixture.driver.readSample(sample).code);
        }
        CHECK(!fixture.driver.stop(300U).ok());
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    return true;
}

bool failedComparisonOfAOneShotEndsInFault()
{
    // Locks of poll(): the fault status, the result, then the two frames of the
    // comparison.
    for (const uint32_t lock : {3U, 4U})
    {
        DriverFixture fixture(false);
        fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(20U);
        fixture.scripted.device().powerOnReset();
        fixture.scripted.advanceTimeMs(60U);
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus, lock, MAX31865Error::BusLockTimeout)));
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::BusLockTimeout,
                 fixture.driver.poll(sample).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK(!fixture.driver.health().configurationKnown);
        CHECK_EQ(0U, sample.flags);
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.readOneShot(sample, 200U).code);
        CHECK(fixture.driver.recover(200U).ok());
        CHECK(fixture.scripted.device().enqueueSample(8000U));
        CHECK_EQ(MAX31865Error::DeviceFault,
                 fixture.driver.readOneShot(sample, 200U).code);
    }

    // A chip that never converted also gives 0000h, but that is no result of a
    // one-shot. The next read compares again.
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::LockBus, 2U, MAX31865Error::BusLockTimeout)));
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::BusLockTimeout,
             fixture.driver.readSample(sample).code);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    return true;
}

bool shortedSensorKeepsItsFault()
{
    for (const bool hasDrdy : {false, true})
    {
        for (const bool continuous : {false, true})
        {
            DriverFixture fixture(hasDrdy);
            fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
            CHECK(fixture.begin().ok());
            for (uint8_t queued = 0U; queued < 8U; ++queued)
            {
                CHECK(fixture.scripted.device().enqueueSample(0U));
            }
            CHECK((continuous
                       ? fixture.driver.startContinuous(100U)
                       : fixture.driver.triggerSingleConversion(100U)).ok());
            fixture.scripted.advanceTimeMs(60U);
            fixture.scripted.resetLog();
            MAX31865Sample sample{};
            const MAX31865Status status = fixture.driver.poll(sample);
            CHECK_EQ(MAX31865Error::DeviceFault, status.code);
            CHECK_EQ(max31865_cmd::FAULT_LOW_THRESHOLD, status.detail);
            CHECK_EQ(1U, sample.rawRegister);
            CHECK_EQ(max31865_cmd::FAULT_LOW_THRESHOLD, sample.faultStatus.raw);
            CHECK_EQ(continuous ? MAX31865State::Converting
                                : MAX31865State::Ready,
                     fixture.driver.state());
            // The result, two frames of the comparison and the fault status.
            CHECK_EQ(4U + (hasDrdy ? 0U : 1U) + (continuous ? 0U : 1U),
                     fixture.scripted.matchingEventCount(EventKind::Transfer));
            // Without DRDY the readiness check also reads the fault status.
            const MAX31865Health health = fixture.driver.health();
            CHECK_EQ(hasDrdy ? 1U : 2U, health.faultObservationCount);
            CHECK(health.configurationKnown);
            CHECK_EQ(MAX31865DriverState::READY, health.driverState);
            if (!continuous)
            {
                continue;
            }
            // If the comparison fails, D0 still counts once.
            fixture.scripted.advanceTimeMs(60U);
            fixture.scripted.resetLog();
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::LockBus, 2U, MAX31865Error::BusLockTimeout)));
            CHECK_EQ(MAX31865Error::BusLockTimeout,
                     fixture.driver.readSample(sample).code);
            CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
            CHECK_EQ(health.faultObservationCount + 1U,
                     fixture.driver.health().faultObservationCount);
            CHECK_EQ(MAX31865Error::DeviceFault,
                     fixture.driver.readSample(sample).code);
        }
    }
    return true;
}

bool goodChipKeepsTheTrustWithIdleLineAnswers()
{
    for (const bool hasDrdy : {false, true})
    {
        for (const bool continuous : {false, true})
        {
            // An open sensor gives FFFFh, but not FFh in the fault status. A
            // shorted one gives a low code. No frame is added, also by stop().
            MAX31865Sample sample{};
            MAX31865Status status{};
            for (const bool open : {true, false})
            {
                const uint32_t frames =
                    1U + (hasDrdy ? 0U : 1U) + (continuous ? 0U : 1U);
                DriverFixture sensor(hasDrdy);
                CHECK(sensor.begin().ok());
                for (uint8_t queued = 0U; queued < 2U; ++queued)
                {
                    CHECK(sensor.scripted.device().enqueueSample(
                        open ? 0x7FFFU : 1U,
                        open ? max31865_cmd::FAULT_HIGH_THRESHOLD : 0U));
                }
                const auto start = [&]() {
                    const MAX31865Status started = continuous
                        ? sensor.driver.startContinuous(100U)
                        : sensor.driver.triggerSingleConversion(100U);
                    sensor.scripted.advanceTimeMs(60U);
                    sensor.scripted.resetLog();
                    return started;
                };
                CHECK(start().ok());
                status = sensor.driver.poll(sample);
                CHECK_EQ(open ? MAX31865Error::DeviceFault
                              : MAX31865Error::ConversionOutOfRange,
                         status.code);
                CHECK_EQ(open ? 0x80 : 0, status.detail);
                CHECK_EQ(frames + (open ? 1U : 0U),
                         sensor.scripted.matchingEventCount(
                             EventKind::Transfer));
                CHECK_EQ(MAX31865DriverState::READY,
                         sensor.driver.health().driverState);
                CHECK(sensor.driver.stop(100U).ok());
                CHECK(start().ok());
                CHECK(sensor.driver.stop(100U).ok());
                // CONFIG, for a one-shot also the discarded result, and
                // without DRDY the fault status.
                CHECK_EQ(continuous ? 1U : hasDrdy ? 2U : 3U,
                         sensor.scripted.matchingEventCount(
                             EventKind::Transfer));
            }

            // Both idle bytes from a chip that holds its settings.
            DriverFixture fixture(hasDrdy);
            fixture.config.transport.transfer = zeroRtdTransfer;
            CHECK(fixture.begin().ok());
            CHECK((continuous
                       ? fixture.driver.startContinuous(100U)
                       : fixture.driver.triggerSingleConversion(100U)).ok());
            MAX31865FaultStatus fault{};
            uint32_t count = 0U;
            for (const uint8_t raw :
                 {uint8_t{0xFFU}, uint8_t{0xFCU}, uint8_t{0xFFU}})
            {
                fixture.scripted.device().setRegisterReadOverride(
                    max31865_cmd::REG_FAULT_STATUS, raw);
                fixture.scripted.resetLog();
                status = fixture.driver.readFaultStatus(fault, 100U);
                CHECK_EQ(MAX31865Error::DeviceFault, status.code);
                CHECK_EQ(0xFC, status.detail);
                CHECK_EQ(raw == 0xFFU ? 3U : 1U,
                         fixture.scripted.matchingEventCount(
                             EventKind::Transfer));
                ++count;
                CHECK_EQ(count, fixture.driver.health().faultObservationCount);
                CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
                CHECK(fixture.driver.health().configurationKnown);
            }
            CHECK(fixture.driver.recover(300U).ok());
            CHECK((continuous
                       ? fixture.driver.startContinuous(100U)
                       : fixture.driver.triggerSingleConversion(100U)).ok());
            fixture.scripted.advanceTimeMs(60U);
            gZeroFrames = 1U;
            CHECK_EQ(MAX31865Error::ConversionOutOfRange,
                     fixture.driver.poll(sample).code);
            CHECK_EQ(0U, gZeroFrames);
            CHECK_EQ(continuous ? MAX31865State::Converting
                                : MAX31865State::Ready,
                     fixture.driver.state());
            CHECK(fixture.driver.health().configurationKnown);
        }
    }

    // A fault cycle has VBIAS on, although the desired idle setting is off.
    DriverFixture cycle;
    CHECK(cycle.begin().ok());
    cycle.scripted.device().setRegisterReadOverride(
        max31865_cmd::REG_FAULT_STATUS, 0xFFU);
    MAX31865FaultStatus fault{};
    CHECK_EQ(MAX31865Error::DeviceFault,
             cycle.driver.runAutomaticFaultDetection(fault, 100U).code);
    CHECK_EQ(0xFCU, fault.raw);
    CHECK_EQ(MAX31865State::Ready, cycle.driver.state());

    // With unknown settings nothing is compared, so recover() goes on.
    DriverFixture lost;
    CHECK(lost.begin().ok());
    CHECK(lost.driver.triggerSingleConversion(100U).ok());
    CHECK(lost.driver.invalidateDeviceState().ok());
    lost.scripted.device().powerOnReset();
    lost.scripted.advanceTimeMs(60U);
    lost.scripted.device().setRegisterReadOverride(
        max31865_cmd::REG_FAULT_STATUS, 0xFFU);
    CHECK(lost.driver.recover(200U).ok());
    CHECK_EQ(MAX31865State::Ready, lost.driver.state());
    return true;
}

bool failedOneShotDiscardClearsFreshnessAndRecoveryRestoresIdle()
{
    for (uint8_t mode = 0U; mode < 2U; ++mode)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(9200U));
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(
            max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            mode == 0U
                ? EventKind::Transfer
                : EventKind::ChipSelectDeassert,
            1U,
            mode == 0U
                ? MAX31865Error::SpiTransferFailed
                : MAX31865Error::ChipSelectFailed)));

        const MAX31865Status stopped = fixture.driver.stop(20U);
        CHECK_EQ(
            mode == 0U
                ? MAX31865Error::SpiTransferFailed
                : MAX31865Error::ChipSelectFailed,
            stopped.code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        fixture.scripted.clearFailures();
        CHECK(fixture.driver.recover(100U).ok());
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        CHECK(!fixture.scripted.device().chipSelected());
        CHECK(!fixture.scripted.device().conversionRunning());
        CHECK_EQ(0U, static_cast<uint8_t>(
                         fixture.scripted.device().registerValue(
                             max31865_cmd::REG_CONFIG) &
                         (max31865_cmd::CONFIG_BIAS |
                          max31865_cmd::CONFIG_AUTO |
                          max31865_cmd::CONFIG_ONE_SHOT)));
    }
    return true;
}

MAX31865Status stuckHighDrdy(void *, MAX31865Pin, bool *level)
{
    *level = true;
    return MAX31865Status::Ok();
}

bool everyFaultStatusReadCountsOnce()
{
    // Threshold faults seen by a readiness check only, with and without DRDY.
    static constexpr uint16_t kCodes[] = {9000U, 500U};
    static constexpr uint8_t kFaults[] = {0x80U, 0x40U};
    for (uint8_t mode = 0U; mode < 4U; ++mode)
    {
        const bool hasDrdy = (mode & 1U) != 0U;
        const size_t kind = mode >> 1U;
        DriverFixture fixture(hasDrdy);
        if (hasDrdy)
        {
            fixture.config.transport.readPin = stuckHighDrdy;
        }
        fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(kCodes[kind]));
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(56U);
        for (uint32_t reads = 1U; reads <= 2U; ++reads)
        {
            bool ready = hasDrdy;
            CHECK(fixture.driver.dataReady(ready).ok());
            CHECK_EQ(!hasDrdy, ready);
            const MAX31865Health health = fixture.driver.health();
            CHECK(health.hasLastFaultStatus);
            CHECK_EQ(kFaults[kind], health.lastFaultStatus);
            CHECK_EQ(reads, health.faultObservationCount);
            CHECK_EQ(reads, health.thresholdFaultObservationCount);
            CHECK_EQ(0U, health.referenceFaultObservationCount);
            CHECK_EQ(0U, health.voltageFaultObservationCount);
        }
        MAX31865FaultStatus fault{};
        CHECK_EQ(MAX31865Error::DeviceFault,
                 fixture.driver.readFaultStatus(fault, 20U).code);
        CHECK_EQ(3U, fixture.driver.health().faultObservationCount);
    }

    // stop() reads a lasting voltage fault before and after the clear. The
    // second answer has undefined D1:D0 set, which are no fault evidence.
    static constexpr uint8_t kAnswers[] = {0xFFU, 0x07U};
    static constexpr uint8_t kDocumented[] = {0xFCU, 0x04U};
    for (uint8_t mode = 0U; mode < 8U; ++mode)
    {
        const bool hasDrdy = (mode & 1U) != 0U;
        const bool uncertain = (mode & 2U) != 0U;
        const size_t answer = mode >> 2U;
        DriverFixture fixture(hasDrdy);
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        if (uncertain)
        {
            // A new object finds the running one-shot, but did not start it.
            fixture.driver.end();
        }
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        fixture.scripted.advanceTimeMs(56U);
        fixture.scripted.device().setRegisterReadOverride(
            max31865_cmd::REG_FAULT_STATUS, kAnswers[answer], 2U);
        const MAX31865Health before = fixture.driver.health();
        const MAX31865Status status = uncertain
            ? fixture.begin()
            : fixture.driver.stop(100U);
        CHECK_EQ(MAX31865Error::DeviceFault, status.code);
        CHECK_EQ(kDocumented[answer], status.detail);
        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(kDocumented[answer], after.lastFaultStatus);
        CHECK_EQ(before.faultObservationCount + 2U,
                 after.faultObservationCount);
        CHECK_EQ(before.voltageFaultObservationCount + 2U,
                 after.voltageFaultObservationCount);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.trackedSuccessCount + 1U, after.trackedSuccessCount);
    }

    // The first answer of a readiness check is masked in the detail as well.
    for (uint8_t mode = 0U; mode < 2U; ++mode)
    {
        DriverFixture fixture(mode != 0U);
        if (mode != 0U)
        {
            fixture.config.transport.readPin = stuckHighDrdy;
        }
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(56U);
        fixture.scripted.device().setRegisterReadOverride(
            max31865_cmd::REG_FAULT_STATUS, 0xFFU);
        bool ready = false;
        const MAX31865Status status = fixture.driver.dataReady(ready);
        CHECK_EQ(MAX31865Error::DeviceFault, status.code);
        CHECK_EQ(0xFC, status.detail);
    }
    return true;
}

bool stopThatCannotRestoreIdleEndsInFault()
{
    for (uint8_t mode = 0U; mode < 2U; ++mode)
    {
        const bool hasDrdy = mode == 0U;
        DriverFixture fixture(hasDrdy);
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(8192U));
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(56U);

        if (!hasDrdy)
        {
            // Before the discard, a refused bus changes nothing.
            fixture.scripted.resetLog();
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::LockBus, 1U, MAX31865Error::BusLockTimeout)));
            CHECK_EQ(MAX31865Error::BusLockTimeout,
                     fixture.driver.stop(20U).code);
            CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
            CHECK(fixture.driver.health().configurationKnown);
        }

        // Locks: fault status (only without DRDY), RTD discard, idle CONFIG.
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            hasDrdy ? 2U : 3U,
            MAX31865Error::BusLockTimeout)));
        CHECK_EQ(MAX31865Error::BusLockTimeout,
                 fixture.driver.stop(20U).code);
        CHECK(!fixture.scripted.device().dataReady());
        CHECK((fixture.scripted.device().registerValue(
                   max31865_cmd::REG_CONFIG) &
               max31865_cmd::CONFIG_BIAS) != 0U);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK(!fixture.driver.health().configurationKnown);

        // An immediate read must not turn this into Ready with VBIAS on.
        MAX31865Sample output{};
        memset(&output, 0xA5, sizeof(output));
        const MAX31865Sample before = output;
        CHECK_EQ(MAX31865Error::ConfigurationUnknown,
                 fixture.driver.readSample(output).code);
        CHECK(memcmp(&output, &before, sizeof(output)) == 0);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());

        CHECK(fixture.driver.recover(100U).ok());
        CHECK_EQ(0U, fixture.scripted.device().registerValue(
                         max31865_cmd::REG_CONFIG));
        MAX31865DeviceInfo info{};
        CHECK(fixture.driver.probe(info).ok());
    }

    // A continuous stop that sent nothing discards nothing either.
    DriverFixture continuous;
    CHECK(continuous.begin().ok());
    CHECK(continuous.driver.startContinuous(100U).ok());
    continuous.scripted.resetLog();
    CHECK(continuous.scripted.addFailure(makeFailure(
        EventKind::LockBus, 1U, MAX31865Error::BusLockTimeout)));
    CHECK_EQ(MAX31865Error::BusLockTimeout,
             continuous.driver.stop(20U).code);
    CHECK_EQ(MAX31865State::Converting, continuous.driver.state());
    CHECK(continuous.driver.stop(20U).ok());
    CHECK_EQ(MAX31865State::Ready, continuous.driver.state());
    return true;
}

bool elapsedReadinessGuardAndHalfRangeServiceAreExplicit()
{
    {
        DriverFixture fixture(false);
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(8000U));
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(
            max31865_cmd::SINGLE_CONVERSION_60HZ_MS);
        bool ready = true;
        CHECK(fixture.driver.dataReady(ready).ok());
        CHECK(!ready);
        fixture.scripted.advanceTimeMs(1U);
        CHECK(fixture.driver.dataReady(ready).ok());
        CHECK(ready);
        CHECK(fixture.driver.stop(20U).ok());
    }

    {
        DriverFixture fixture(false);
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(
            static_cast<uint32_t>(INT32_MAX) - 1U);
        fixture.driver.tick(fixture.scripted.nowMs());
        bool ready = false;
        CHECK(fixture.driver.dataReady(ready).ok());
        CHECK(ready);
        CHECK(fixture.driver.stop(20U).ok());
    }
    return true;
}

bool elapsedReadinessSpiProofRecoversTransportHealth()
{
    DriverFixture fixture(false);
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        1U,
        MAX31865Error::SpiTransferFailed)));

    bool ready = false;
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.dataReady(ready).code);
    CHECK_EQ(1U, fixture.driver.health().consecutiveFailures);
    CHECK_EQ(MAX31865DriverState::DEGRADED,
             fixture.driver.health().driverState);

    fixture.scripted.clearFailures();
    CHECK(fixture.driver.dataReady(ready).ok());
    CHECK(ready);
    CHECK_EQ(0U, fixture.driver.health().consecutiveFailures);
    CHECK_EQ(MAX31865DriverState::READY,
             fixture.driver.health().driverState);
    CHECK(fixture.driver.stop(20U).ok());
    return true;
}

bool spiBackedNoDataClearsFailureStreakWithoutBecomingFailure()
{
    for (uint8_t useReadSingle = 0U; useReadSingle < 2U; ++useReadSingle)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        fixture.scripted.advanceTimeMs(
            max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);

        // Establish one tracked transport failure while leaving conversion
        // state usable, then let the next readiness check complete a real SPI
        // FAULT_STATUS proof whose terminal availability result is NoData.
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ReadDrdy,
            1U,
            MAX31865Error::GpioFailed)));
        bool ready = true;
        CHECK_EQ(MAX31865Error::GpioFailed,
                 fixture.driver.dataReady(ready).code);
        const MAX31865Health before = fixture.driver.health();
        CHECK_EQ(1U, before.consecutiveFailures);

        fixture.scripted.clearFailures();
        fixture.scripted.resetLog();
        fixture.scripted.device().setRegisterReadOverride(
            max31865_cmd::REG_FAULT_STATUS,
            0U);
        MAX31865Sample sample{};
        memset(&sample, 0xA5, sizeof(sample));
        const MAX31865Sample sampleBefore = sample;
        const MAX31865Status status = useReadSingle == 0U
            ? fixture.driver.poll(sample)
            : fixture.driver.readSingle(sample, 0U);
        CHECK_EQ(MAX31865Error::NoData, status.code);
        CHECK(memcmp(&sample, &sampleBefore, sizeof(sample)) == 0);
        CHECK_EQ(1U, fixture.scripted.matchingEventCount(EventKind::Transfer));

        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(before.trackedSuccessCount + 1U,
                 after.trackedSuccessCount);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(0U, after.consecutiveFailures);
        CHECK_EQ(MAX31865DriverState::READY, after.driverState);
        CHECK_EQ(before.noDataCount + 1U, after.noDataCount);
        CHECK_EQ(before.operationTimeoutCount, after.operationTimeoutCount);
        CHECK_EQ(before.drdyTimeoutCount, after.drdyTimeoutCount);
        CHECK_EQ(MAX31865State::Converting, after.state);
        CHECK(after.configurationKnown);
        CHECK_EQ(MAX31865Error::NoData, after.lastOperation.code);
        CHECK(!fixture.scripted.busLocked());
    }
    return true;
}

bool gDrdyLineBroken = false;

MAX31865Status breakableDrdy(void *user, MAX31865Pin, bool *level)
{
    *level = true;
    return gDrdyLineBroken
        ? MAX31865Status::Ok()
        : static_cast<ScriptedMax31865Transport *>(user)->readDrdy(*level);
}

bool drdyThatStaysHighEndsTheWait()
{
    // Group [sample], id 06. Two of the longest conversions plus one clock
    // step: 55 or 66 ms for the first, 18 or 21 ms for a later one.
    struct Vector
    {
        MAX31865Filter filter;
        bool continuous;
        uint32_t firstMs;
        uint32_t laterMs;
    };
    static const Vector kVectors[] = {
        {MAX31865Filter::Hz60, false, 111U, 0U},
        {MAX31865Filter::Hz50, false, 133U, 0U},
        {MAX31865Filter::Hz60, true, 74U, 37U},
        {MAX31865Filter::Hz50, true, 88U, 43U}};
    for (const Vector &vector : kVectors)
    {
        for (uint8_t mode = 0U; mode < 8U; ++mode)
        {
            const bool afterResult = (mode & 1U) != 0U;
            const bool throughRecover = (mode & 2U) != 0U;
            const bool throughPoll = (mode & 4U) != 0U;
            if (afterResult && !vector.continuous)
            {
                continue;
            }
            gDrdyLineBroken = !afterResult;
            DriverFixture fixture;
            fixture.config.transport.readPin = breakableDrdy;
            fixture.config.initialDeviceConfig.filter = vector.filter;
            fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
            CHECK(fixture.begin().ok());
            CHECK(fixture.scripted.device().enqueueSample(4100U));
            CHECK((vector.continuous
                       ? fixture.driver.startContinuous(100U)
                       : fixture.driver.triggerSingleConversion(100U)).ok());
            MAX31865Sample sample{};
            if (afterResult)
            {
                // Before the end of the longest first conversion. The new limit
                // must still count from here.
                fixture.scripted.advanceTimeMs(
                    vector.filter == MAX31865Filter::Hz60 ? 55U : 66U);
                CHECK((throughPoll ? fixture.driver.poll(sample)
                                   : fixture.driver.readSingle(sample, 0U))
                          .ok());
                gDrdyLineBroken = true;
            }
            const uint64_t limitMs = fixture.scripted.timeUs() / 1000U +
                (afterResult ? vector.laterMs : vector.firstMs);
            const auto check = [&](uint64_t atMs) {
                bool ready = false;
                fixture.scripted.setTimeUs(atMs * 1000U);
                const MAX31865Status status = throughPoll
                    ? fixture.driver.poll(sample)
                    : fixture.driver.dataReady(ready);
                return ready ? MAX31865Error::Ok : status.code;
            };
            const MAX31865Error waiting = throughPoll
                ? MAX31865Error::NoData
                : MAX31865Error::Ok;
            for (uint32_t before = 30U; before > 0U; --before)
            {
                CHECK_EQ(waiting, check(limitMs - before));
            }
            const uint32_t timeouts =
                fixture.driver.health().drdyTimeoutCount;
            CHECK_EQ(MAX31865Error::DrdyTimeout, check(limitMs));
            CHECK_EQ(MAX31865Error::DrdyTimeout, check(limitMs + 1U));
            CHECK_EQ(2U, fixture.driver.health().consecutiveFailures);
            CHECK_EQ(timeouts + 2U, fixture.driver.health().drdyTimeoutCount);
            CHECK_EQ(afterResult ? 1U : 0U, sample.sampleCounter);
            CHECK_EQ(MAX31865State::Converting, fixture.driver.state());
            CHECK_EQ(MAX31865Error::Busy,
                     fixture.driver.startContinuous(100U).code);

            // The next start works after stop() or recover().
            fixture.scripted.resetLog();
            CHECK((throughRecover ? fixture.driver.recover(20U)
                                  : fixture.driver.stop(20U)).ok());
            CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
            CHECK_EQ(timeouts + 2U, fixture.driver.health().drdyTimeoutCount);
            gDrdyLineBroken = false;
            CHECK(fixture.scripted.device().enqueueSample(4200U));
            fixture.scripted.resetLog();
            CHECK(fixture.driver.readOneShot(sample, 100U).ok());
            CHECK_EQ(4200U, sample.rawCode);
        }
    }

    // A blocking read ends with it too, and stop() does not need a poll.
    gDrdyLineBroken = true;
    DriverFixture blocking;
    blocking.config.transport.readPin = breakableDrdy;
    CHECK(blocking.begin().ok());
    MAX31865Sample sample{};
    uint64_t startUs = blocking.scripted.timeUs();
    blocking.scripted.resetLog();
    CHECK_EQ(MAX31865Error::DrdyTimeout,
             blocking.driver.readOneShot(sample, 5000U).code);
    CHECK(blocking.scripted.timeUs() - startUs < 115000U);
    CHECK(blocking.driver.stop(20U).ok());
    CHECK(blocking.driver.triggerSingleConversion(100U).ok());
    startUs = blocking.scripted.timeUs();
    blocking.scripted.resetLog();
    CHECK(blocking.driver.stop(5000U).ok());
    CHECK(blocking.scripted.timeUs() - startUs >= 110000U);
    CHECK(blocking.scripted.timeUs() - startUs < 115000U);
    CHECK(!blocking.scripted.device().conversionRunning());
    return true;
}

bool drdyTimeoutHoldsWhenTheClockWraps()
{
    // 2^32 ms are 49.7 days. 25 days are more than half of it.
    static constexpr uint64_t kDayUs = 86400000000U;
    static constexpr uint64_t kWrapUs = 4294967296000U;
    gDrdyLineBroken = true;
    for (const bool continuous : {false, true})
    {
        DriverFixture fixture;
        fixture.config.transport.readPin = breakableDrdy;
        CHECK(fixture.begin().ok());
        const auto start = [&]() {
            CHECK(fixture.scripted.device().enqueueSample(4100U));
            return (continuous ? fixture.driver.startContinuous(100U)
                               : fixture.driver.triggerSingleConversion(100U))
                .ok();
        };
        CHECK(start());
        // The first poll comes late.
        MAX31865Sample sample{};
        fixture.scripted.advanceTimeUs(25U * kDayUs);
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);
        CHECK(fixture.driver.stop(20U).ok());

        // The end stays the end, also when the clock reads as at the start.
        CHECK(start());
        const uint64_t startedUs = fixture.scripted.timeUs();
        fixture.scripted.advanceTimeMs(120U);
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);
        fixture.scripted.setTimeUs(startedUs + kWrapUs);
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);

        // A result that comes after all is read, and the wait starts again.
        gDrdyLineBroken = false;
        fixture.scripted.resetLog();
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(1U, sample.sampleCounter);
        gDrdyLineBroken = true;
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
    }
    return true;
}

bool immediateReadLeavesTheDrdyLimit()
{
    struct Vector
    {
        MAX31865Filter filter;
        uint32_t firstMs;
        uint32_t laterMs;
    };
    static const Vector kVectors[] = {{MAX31865Filter::Hz60, 74U, 37U},
                                      {MAX31865Filter::Hz50, 88U, 43U}};
    for (const Vector &vector : kVectors)
    {
        for (const uint32_t readAtMs : {1U, 5U, 20U, 70U})
        {
            for (const bool broken : {false, true})
            {
                gDrdyLineBroken = broken;
                DriverFixture fixture;
                fixture.config.transport.readPin = breakableDrdy;
                fixture.config.initialDeviceConfig.filter = vector.filter;
                CHECK(fixture.begin().ok());
                // The chip needs an old result for the immediate read.
                CHECK(fixture.scripted.device().enqueueSample(4000U));
                CHECK(fixture.scripted.device().enqueueSample(4100U));
                MAX31865Sample sample{};
                CHECK(fixture.driver.triggerSingleConversion(100U).ok());
                fixture.scripted.advanceTimeMs(60U);
                CHECK(fixture.driver.stop(200U).ok());
                CHECK(fixture.driver.startContinuous(100U).ok());
                const uint64_t startUs = fixture.scripted.timeUs();
                fixture.scripted.setTimeUs(startUs + readAtMs * 1000U);
                fixture.scripted.resetLog();
                CHECK(fixture.driver.readSample(sample).ok());
                if (!broken)
                {
                    // The first result needs 55 or 66 ms.
                    CHECK(fixture.driver.readSingle(sample, 200U).ok());
                    CHECK(fixture.scripted.timeUs() - startUs >= 50000U);
                    continue;
                }
                // An early read moves nothing. A read after the first result
                // counts like every other result.
                const uint64_t limitUs = readAtMs < 50U
                    ? startUs + vector.firstMs * 1000U
                    : fixture.scripted.timeUs() + vector.laterMs * 1000U;
                fixture.scripted.setTimeUs(limitUs - 2000U);
                CHECK_EQ(MAX31865Error::NoData,
                         fixture.driver.poll(sample).code);
                fixture.scripted.setTimeUs(limitUs + 1000U);
                CHECK_EQ(MAX31865Error::DrdyTimeout,
                         fixture.driver.poll(sample).code);
            }
        }
    }
    return true;
}

bool immediateReadEndsAnEarlierDrdyTimeout()
{
    // Also a frame with a fault proves that the chip still converts.
    for (const uint8_t faults :
         {uint8_t{0U}, uint8_t{max31865_cmd::FAULT_HIGH_THRESHOLD}})
    {
        gDrdyLineBroken = true;
        DriverFixture fixture;
        fixture.config.transport.readPin = breakableDrdy;
        CHECK(fixture.begin().ok());
        for (uint8_t queued = 0U; queued < 8U; ++queued)
        {
            CHECK(fixture.scripted.device().enqueueSample(4100U, faults));
        }
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(80U);
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);
        gDrdyLineBroken = false;
        CHECK_EQ(faults == 0U ? MAX31865Error::Ok : MAX31865Error::DeviceFault,
                 fixture.driver.readSample(sample).code);
        CHECK_EQ(4100U, sample.rawCode);
        fixture.scripted.advanceTimeMs(2U);
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
        CHECK_EQ(1U, fixture.driver.health().drdyTimeoutCount);
    }

    // The registers of a restarted chip end nothing. A frame that came too
    // late was not looked at, and a failed comparison proves nothing. stop()
    // must still notice the restart.
    for (const MAX31865Error error :
         {MAX31865Error::RegisterVerifyFailed, MAX31865Error::OperationTimeout,
          MAX31865Error::BusLockTimeout})
    {
        const bool noticed = error == MAX31865Error::RegisterVerifyFailed;
        gDrdyLineBroken = false;
        DriverFixture fixture;
        fixture.config.initialDeviceConfig.thresholds = {1000U, 7000U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.device().powerOnReset();
        fixture.scripted.advanceTimeMs(80U);
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);
        fixture.scripted.resetLog();
        if (error == MAX31865Error::OperationTimeout)
        {
            CHECK(fixture.scripted.addFailure(makeTimedSuccess(
                EventKind::Transfer, 1U, 20000U)));
        }
        if (error == MAX31865Error::BusLockTimeout)
        {
            CHECK(fixture.scripted.addFailure(
                makeFailure(EventKind::LockBus, 2U, error)));
        }
        CHECK_EQ(error, fixture.driver.readSample(sample, 10U).code);
        CHECK_EQ(noticed ? MAX31865Error::ConfigurationUnknown
                         : MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.stop(100U).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    return true;
}

uint32_t gPauseMs = 0U;

// The task is held once, right after it saw a high pin.
MAX31865Status pausingDrdy(void *user, MAX31865Pin pin, bool *level)
{
    const MAX31865Status status = breakableDrdy(user, pin, level);
    if (*level)
    {
        static_cast<ScriptedMax31865Transport *>(user)->advanceTimeMs(gPauseMs);
        gPauseMs = 0U;
    }
    return status;
}

bool pauseAfterThePinReadIsNoDrdyTimeout()
{
    gDrdyLineBroken = false;
    for (const bool continuous : {false, true})
    {
        gPauseMs = 0U;
        DriverFixture fixture;
        fixture.config.transport.readPin = pausingDrdy;
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(4100U));
        CHECK(fixture.scripted.device().enqueueSample(4100U));
        MAX31865Sample sample{};
        if (continuous)
        {
            CHECK(fixture.driver.startContinuous(100U).ok());
            CHECK(fixture.driver.readSingle(sample, 200U).ok());
            fixture.scripted.advanceTimeMs(16U);
            gPauseMs = 25U;
        }
        else
        {
            CHECK(fixture.driver.triggerSingleConversion(100U).ok());
            fixture.scripted.advanceTimeMs(50U);
            gPauseMs = 65U;
        }
        // Without the pause the chip has no result yet.
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample, 200U).code);
        CHECK_EQ(0U, gPauseMs);
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(0U, fixture.driver.health().drdyTimeoutCount);
    }

    // The same for a result that is late, but not yet by one conversion.
    DriverFixture fixture;
    fixture.config.transport.readPin = pausingDrdy;
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(4100U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(60U);
    gDrdyLineBroken = true;
    gPauseMs = 60U;
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample, 200U).code);
    CHECK_EQ(0U, gPauseMs);
    gDrdyLineBroken = false;
    CHECK(fixture.driver.poll(sample).ok());
    return true;
}

bool workingDrdyNeverTimesOut()
{
    for (const MAX31865Filter filter :
         {MAX31865Filter::Hz60, MAX31865Filter::Hz50})
    {
        // From several polls per conversion to one poll per ten.
        for (const uint32_t periodMs : {1U, 5U, 17U, 18U, 19U, 36U, 37U, 200U})
        {
            DriverFixture fixture;
            fixture.config.initialDeviceConfig.filter = filter;
            CHECK(fixture.begin().ok());
            for (uint8_t queued = 0U; queued < 32U; ++queued)
            {
                CHECK(fixture.scripted.device().enqueueSample(4100U));
            }
            CHECK(fixture.driver.startContinuous(100U).ok());
            MAX31865Sample sample{};
            for (uint32_t atMs = 0U; atMs < 500U; atMs += periodMs)
            {
                fixture.scripted.resetLog();
                fixture.scripted.advanceTimeMs(periodMs);
                const MAX31865Status status = fixture.driver.poll(sample);
                CHECK(status.ok() || status.code == MAX31865Error::NoData);
            }
            CHECK(sample.sampleCounter >= 2U);
            CHECK_EQ(0U, fixture.driver.health().drdyTimeoutCount);
        }
    }
    return true;
}

bool voltageFaultHidesTheDrdyTimeout()
{
    for (const bool continuous : {false, true})
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK((continuous
                   ? fixture.driver.startContinuous(100U)
                   : fixture.driver.triggerSingleConversion(100U)).ok());
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        MAX31865Sample sample{};
        for (uint8_t round = 0U; round < 10U; ++round)
        {
            fixture.scripted.advanceTimeMs(60U);
            CHECK_EQ(MAX31865Error::DeviceFault,
                     fixture.driver.poll(sample).code);
        }
        CHECK_EQ(0U, fixture.driver.health().drdyTimeoutCount);
    }
    return true;
}

bool stopAfterADrdyTimeoutChecksTheSettings()
{
    // No result can also mean that the chip restarted or is gone.
    for (uint8_t mode = 0U; mode < 8U; ++mode)
    {
        const bool continuous = (mode & 1U) != 0U;
        const bool gone = (mode & 2U) != 0U;
        const bool polled = (mode & 4U) != 0U;
        if (continuous && !polled)
        {
            continue; // stop() does not wait here, so it cannot notice.
        }
        gDrdyLineBroken = gone;
        DriverFixture fixture;
        fixture.config.transport.readPin = breakableDrdy;
        fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
        CHECK(fixture.begin().ok());
        CHECK((continuous
                   ? fixture.driver.startContinuous(100U)
                   : fixture.driver.triggerSingleConversion(100U)).ok());
        if (gone)
        {
            fixture.scripted.device().disconnectAfterFrames(0U);
        }
        else
        {
            fixture.scripted.device().powerOnReset();
        }
        fixture.scripted.advanceTimeMs(120U);
        MAX31865Sample sample{};
        CHECK(!polled || fixture.driver.poll(sample).code ==
                             MAX31865Error::DrdyTimeout);
        // No wait is left. A driver that waits fails here and does not fill
        // the event log.
        fixture.scripted.resetLog();
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.stop(20U).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK(!fixture.driver.health().configurationKnown);

        fixture.scripted.device().reconnect();
        CHECK(fixture.driver.recover(100U).ok());
        MAX31865FaultThresholds thresholds{};
        CHECK(fixture.driver.readFaultThresholdsRaw(thresholds, 100U).ok());
        CHECK_EQ(1000U, thresholds.lowCode);

        // The check belongs to this one timeout only.
        fixture.scripted.resetLog();
        CHECK(fixture.driver.stop(100U).ok());
        CHECK_EQ(1U, fixture.scripted.matchingEventCount(EventKind::Transfer));
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.resetLog();
        CHECK(fixture.driver.stop(100U).ok());
        CHECK_EQ(1U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }
    return true;
}

bool stopAfterADrdyTimeoutKeepsErrorsAndNewFaults()
{
    for (const bool writeFails : {true, false})
    {
        gDrdyLineBroken = true;
        DriverFixture fixture;
        fixture.config.transport.readPin = breakableDrdy;
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(120U);
        fixture.scripted.resetLog();
        if (writeFails)
        {
            // The fault check works, the idle write does not. The one-shot is
            // over, so recover() starts with its settings and not with a wait.
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::Transfer, 2U, MAX31865Error::SpiTransferFailed)));
            CHECK_EQ(MAX31865Error::SpiTransferFailed,
                     fixture.driver.stop(20U).code);
            CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
            fixture.scripted.resetLog();
            fixture.scripted.clearFailures();
            CHECK(fixture.driver.recover(20U).ok());
            // Up to the first write it reads only CONFIG (00h).
            uint8_t sent = 0U;
            for (size_t index = 0U; sent == 0U; ++index)
            {
                const TransportEvent &event = fixture.scripted.event(index);
                sent = event.kind == EventKind::Transfer ? event.tx[0] : 0U;
            }
            CHECK_EQ(0x80U, sent);
            continue;
        }
        // A voltage fault after the timeout stops the converter. stop()
        // clears it and then waits the whole time again.
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::DrdyTimeout, fixture.driver.poll(sample).code);
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.poll(sample).code);
        fixture.scripted.device().setFaultInputs(0U);
        const uint64_t startedUs = fixture.scripted.timeUs();
        CHECK(fixture.driver.stop(200U).ok());
        CHECK(fixture.scripted.timeUs() - startedUs >= 110000U);
    }
    return true;
}

uint32_t gClockStepMs = 1U;
uint32_t gClockBackMs = 0U;

// A clock that only shows full steps, for example a 100 Hz tick count, and
// that can be corrected backwards.
uint32_t steppedNowMs(void *user)
{
    const uint32_t exact =
        static_cast<ScriptedMax31865Transport *>(user)->nowMs() - gClockBackMs;
    return exact - exact % gClockStepMs;
}

bool conversionWaitSurvivesClockCorrections()
{
    for (const uint32_t stepMs : {1U, 1000U})
    {
        // The last value is far more than the tolerance of 60 s.
        for (const uint32_t backMs : {59950U, 60000U, 600000U})
        {
            for (const bool hasDrdy : {true, false})
            {
                gClockStepMs = stepMs;
                gClockBackMs = 0U;
                DriverFixture fixture(hasDrdy);
                fixture.config.transport.nowMs = steppedNowMs;
                fixture.config.clockResolutionMs = stepMs;
                fixture.config.defaultOperationTimeoutMs = 4000U;
                fixture.scripted.setTimeUs(3600000000U);
                CHECK(fixture.begin().ok());
                CHECK(fixture.scripted.device().enqueueSample(4100U));
                CHECK(fixture.driver.triggerSingleConversion(4000U).ok());
                fixture.scripted.advanceTimeMs(5U);
                gClockBackMs = backMs;
                if (backMs <= 60000U)
                {
                    bool ready = true;
                    CHECK(fixture.driver.dataReady(ready).ok());
                    CHECK(!ready);
                }
                // The chip needs 55 ms. The clock needs up to 60 s if it was
                // corrected within the tolerance, and nothing after that.
                fixture.scripted.advanceTimeMs(
                    hasDrdy || backMs > 60000U ? 55U : 62000U);
                MAX31865Sample sample{};
                CHECK(fixture.driver.poll(sample).ok());
                CHECK_EQ(4100U, sample.rawCode);
            }
        }
    }
    gClockStepMs = 1U;
    gClockBackMs = 0U;
    return true;
}

bool lateCallsStillEndTheWait()
{
    static constexpr uint64_t kDayUs = 86400000000U;
    for (const bool hasDrdy : {true, false})
    {
        for (const uint64_t days : {25U, 35U, 49U})
        {
            DriverFixture lost(hasDrdy);
            CHECK(lost.begin().ok());
            CHECK(lost.driver.triggerSingleConversion(100U).ok());
            CHECK(lost.driver.invalidateDeviceState().ok());
            lost.scripted.advanceTimeUs(days * kDayUs);
            lost.scripted.resetLog();
            CHECK(lost.driver.recover(100U).ok());
            CHECK_EQ(MAX31865State::Ready, lost.driver.state());

            DriverFixture late(hasDrdy);
            CHECK(late.begin().ok());
            CHECK(late.scripted.device().enqueueSample(4100U));
            CHECK(late.driver.triggerSingleConversion(100U).ok());
            late.scripted.advanceTimeUs(days * kDayUs);
            late.scripted.resetLog();
            MAX31865Sample sample{};
            CHECK(late.driver.readSingle(sample, 100U).ok());
            CHECK_EQ(4100U, sample.rawCode);
        }
    }
    return true;
}

bool waitsLastWholeClockStepsPlusOne()
{
    // Groups [wait] and [wait_anchor] of the driver rules with the waits of
    // this chip. The wait counts from the reading after the transfer.
    struct Vector
    {
        uint32_t resolutionMs; // 0 counts as 1.
        MAX31865Filter filter;
        uint32_t firstMs;
        uint32_t laterMs;
    };
    static const Vector kVectors[] = {
        {0U, MAX31865Filter::Hz60, 56U, 19U},
        {1U, MAX31865Filter::Hz60, 56U, 19U},
        {1U, MAX31865Filter::Hz50, 67U, 22U},
        {10U, MAX31865Filter::Hz60, 70U, 30U},
        {10U, MAX31865Filter::Hz50, 80U, 40U},
        {16U, MAX31865Filter::Hz60, 80U, 48U},
        {16U, MAX31865Filter::Hz50, 96U, 48U}};
    for (const Vector &vector : kVectors)
    {
        const uint32_t stepMs =
            vector.resolutionMs == 0U ? 1U : vector.resolutionMs;
        gClockStepMs = stepMs;
        for (const bool continuous : {false, true})
        {
            DriverFixture fixture(false);
            fixture.config.transport.nowMs = steppedNowMs;
            fixture.config.clockResolutionMs = vector.resolutionMs;
            fixture.config.initialDeviceConfig.filter = vector.filter;
            CHECK(fixture.begin().ok());
            for (uint8_t sample = 0U; sample < 3U; ++sample)
            {
                CHECK(fixture.scripted.device().enqueueSample(8192U));
            }
            // Start on a full step. The last start frame takes 12 ms.
            fixture.scripted.setTimeUs(4800000U - 12000U - 2100U);
            fixture.scripted.resetLog();
            CHECK(fixture.scripted.addFailure(makeTimedSuccess(
                EventKind::Transfer, 4U, 12000U)));
            CHECK((continuous
                       ? fixture.driver.startContinuous(500U)
                       : fixture.driver.triggerSingleConversion(500U)).ok());
            const uint64_t nowUs = fixture.scripted.timeUs();
            const uint32_t startMs =
                static_cast<uint32_t>(nowUs / 1000U) / stepMs * stepMs;
            uint32_t doneMs = startMs + vector.firstMs;
            for (uint8_t sample = 0U; sample < (continuous ? 2U : 1U); ++sample)
            {
                MAX31865Sample out{};
                fixture.scripted.setTimeUs(
                    static_cast<uint64_t>(doneMs) * 1000U - 1U);
                CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(out).code);
                fixture.scripted.setTimeUs(
                    static_cast<uint64_t>(doneMs) * 1000U);
                CHECK(fixture.driver.poll(out).ok());
                doneMs += vector.laterMs;
            }
        }

        // The blocking calls and the settling sleep work with such a clock.
        for (const bool hasDrdy : {false, true})
        {
            DriverFixture fixture(hasDrdy);
            fixture.config.transport.nowMs = steppedNowMs;
            fixture.config.clockResolutionMs = vector.resolutionMs;
            fixture.config.powerReadyDelayMs = 2U;
            CHECK(fixture.begin().ok());
            MAX31865Sample out{};
            CHECK(fixture.scripted.device().enqueueSample(8192U));
            CHECK(fixture.driver.readOneShot(out, 500U).ok());
            CHECK(fixture.driver.triggerSingleConversion(500U).ok());
            CHECK(fixture.driver.stop(500U).ok());
            MAX31865FaultStatus fault{};
            CHECK(fixture.driver.runAutomaticFaultDetection(fault, 500U).ok());

            // A clock that stands still ends every wait loop.
            for (uint8_t loop = 0U; loop < 4U; ++loop)
            {
                DriverFixture stopped(hasDrdy);
                stopped.config.transport.nowMs = steppedNowMs;
                stopped.config.clockResolutionMs = vector.resolutionMs;
                CHECK(stopped.begin().ok());
                const bool armed = loop == 1U || loop == 2U;
                CHECK(!armed ||
                      stopped.driver.triggerSingleConversion(500U).ok());
                CHECK(loop != 2U ||
                      stopped.driver.invalidateDeviceState().ok());
                stopped.scripted.setSleepAdvancesTime(false);
                stopped.scripted.setDelayAdvancesTime(false);
                const MAX31865Status status =
                    loop == 0U ? stopped.driver.readOneShot(out, 500U)
                    : loop == 1U ? stopped.driver.stop(500U)
                    : loop == 2U ? stopped.driver.recover(500U)
                    : stopped.driver.runAutomaticFaultDetection(fault, 500U);
                // The cleanup of a fault cycle waits too and fails the same.
                CHECK(status.code == MAX31865Error::TimingUnavailable ||
                      (loop == 3U && status.detail == 0x0707 &&
                       status.code == MAX31865Error::RestoreFailed));
            }
        }
    }
    gClockStepMs = 1U;
    return true;
}

bool laterTimeoutKeepsTheEarlierError()
{
    // The clock passes the limit at the last reading of each call.
    for (uint8_t step = 0U; step < 4U; ++step)
    {
        uint32_t readings = 0U;
        for (const bool late : {false, true})
        {
            DriverFixture fixture;
            CHECK(fixture.begin().ok());
            MAX31865Sample sample{};
            MAX31865Error expected = MAX31865Error::GpioFailed;
            if (step == 1U)
            {
                // An uncertain one-shot, 4th frame of the start.
                fixture.scripted.resetLog();
                CHECK(fixture.scripted.addFailure(makeFailure(
                    EventKind::Transfer, 4U,
                    MAX31865Error::SpiTransferFailed)));
                CHECK(!fixture.driver.triggerSingleConversion(10U).ok());
                fixture.scripted.advanceTimeMs(60U);
            }
            if (step >= 2U)
            {
                CHECK(fixture.scripted.device().enqueueSample(
                    1U, step == 2U ? 0U : 0x80U));
                CHECK(fixture.driver.startContinuous(100U).ok());
                fixture.scripted.advanceTimeMs(56U);
                expected = step == 2U ? MAX31865Error::ConversionOutOfRange
                                      : MAX31865Error::SpiTransferFailed;
            }
            fixture.scripted.clearFailures();
            fixture.scripted.resetLog();
            if (step < 2U)
            {
                CHECK(fixture.scripted.addFailure(makeFailure(
                    EventKind::ReadDrdy, 1U, MAX31865Error::GpioFailed,
                    FailureEffect::NotApplied, late ? 100000U : 0U)));
            }
            else if (step == 3U)
            {
                CHECK(fixture.scripted.addFailure(makeFailure(
                    EventKind::Transfer, 2U,
                    MAX31865Error::SpiTransferFailed)));
            }
            const uint32_t before = fixture.scripted.nowMsCallCount();
            const uint32_t timeouts =
                fixture.driver.health().operationTimeoutCount;
            if (late && step >= 2U)
            {
                fixture.scripted.setNowMsAdvanceUsOnCall(
                    before + readings, 100000U);
            }
            const MAX31865Status status = step == 0U
                ? fixture.driver.startContinuous(100U)
                : step == 1U ? fixture.driver.recover(100U)
                             : fixture.driver.readSample(sample, 100U);
            readings = fixture.scripted.nowMsCallCount() - before;
            CHECK_EQ(expected, status.code);
            CHECK_EQ(timeouts + (late ? 1U : 0U),
                     fixture.driver.health().operationTimeoutCount);
        }
    }
    return true;
}

bool sampleVectorsGiveEachConversionOnce()
{
    // Group [sample], ids 01 to 03.
    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        CHECK(fixture.begin().ok());
        for (uint16_t code = 9001U; code <= 9004U; ++code)
        {
            CHECK(fixture.scripted.device().enqueueSample(code));
        }
        CHECK(fixture.driver.startContinuous(100U).ok());
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
        fixture.scripted.advanceTimeMs(56U); // Conversion 1.
        fixture.scripted.resetLog();
        // 03: nothing was sent, so the result is still waiting.
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus, 1U, MAX31865Error::BusLockTimeout)));
        CHECK_EQ(MAX31865Error::BusLockTimeout,
                 fixture.driver.poll(sample).code);
        CHECK_EQ(0U, sample.sampleCounter);
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(9001U, sample.rawCode);
        CHECK_EQ(1U, sample.sampleCounter);
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
        CHECK_EQ(1U, sample.sampleCounter);
        fixture.scripted.advanceTimeMs(19U); // Conversion 2.
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(9002U, sample.rawCode);
        CHECK_EQ(2U, sample.sampleCounter);
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);

        // 02: the failed read took the ready sign. The driver cannot know
        // that and refuses until recover() and a new start.
        fixture.scripted.advanceTimeMs(19U); // Conversion 3.
        fixture.scripted.resetLog();
        fixture.scripted.clearFailures();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer, hasDrdy ? 1U : 2U,
            MAX31865Error::SpiTransferFailed, FailureEffect::Applied)));
        CHECK_EQ(MAX31865Error::SpiTransferFailed,
                 fixture.driver.poll(sample).code);
        CHECK_EQ(9002U, sample.rawCode);
        CHECK_EQ(2U, sample.sampleCounter);
        CHECK_EQ(MAX31865Error::ConfigurationUnknown,
                 fixture.driver.poll(sample).code);
        CHECK(fixture.driver.recover(100U).ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
        fixture.scripted.advanceTimeMs(56U); // Conversion 4.
        CHECK(fixture.driver.poll(sample).ok());
        CHECK_EQ(9004U, sample.rawCode);
        CHECK_EQ(3U, sample.sampleCounter);
    }
    return true;
}

bool immediateReadMarksASampleThatMayBeOld()
{
    static_assert(MAX31865_SAMPLE_FLAG_MAY_BE_OLD == 0x20U, "flag value");
    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(8192U));
        CHECK(fixture.scripted.device().enqueueSample(8192U, 0x80U));
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(56U);
        MAX31865Sample sample{};
        CHECK(fixture.driver.poll(sample).ok());
        CHECK((sample.flags & MAX31865_SAMPLE_FLAG_MAY_BE_OLD) == 0U);
        // The same conversion again: valid data, but nothing proves it is new.
        CHECK(fixture.driver.readSample(sample).ok());
        CHECK((sample.flags & MAX31865_SAMPLE_FLAG_DATA_VALID) != 0U);
        CHECK((sample.flags & MAX31865_SAMPLE_FLAG_MAY_BE_OLD) != 0U);
        // A fault frame carries the mark too.
        fixture.scripted.advanceTimeMs(18U);
        CHECK_EQ(MAX31865Error::DeviceFault,
                 fixture.driver.readSample(sample).code);
        CHECK((sample.flags & MAX31865_SAMPLE_FLAG_MAY_BE_OLD) != 0U);
    }
    return true;
}

} // namespace

int main()
{
    const TestCase tests[] = {
        {"trigger/poll metadata", triggerPollAndMetadataConsumeExactlyOneOneShot},
        {"immediate read guard", immediateReadIsRejectedOnlyDuringArmedOneShot},
        {"bounded readSingle timeout",
         readSingleWaitIsBoundedAndTimeoutLeavesConversionStoppable},
        {"composite one-shot cleanup",
         compositeOneShotRestoresIdleBiasAndCommitsMetadata},
        {"continuous DRDY sampling",
         continuousDrdySamplingRemainsArmedAcrossReads},
        {"elapsed readiness and zero-I/O tick",
         elapsedReadinessWorksWithoutDrdyAndTickPerformsNoCallbacks},
        {"continuous tick overruns", continuousTickAccountsForAllElapsedOverruns},
        {"late poll freshness 60 Hz",
         latePollCannotRepublishConversion<MAX31865Filter::Hz60>},
        {"late poll freshness 50 Hz",
         latePollCannotRepublishConversion<MAX31865Filter::Hz50>},
        {"late elapsed cadence", lateElapsedReadPreservesContinuousCadence},
        {"GPIO failure", gpioFailurePreservesReadinessOutputAndIsTracked},
        {"timed GPIO failure provenance",
         timedGpioFailureRetainsFailureAndDeadlineProvenance},
        {"sample transfer failure", sampleTransferFailurePreservesOutputAndCountsDrop},
        {"RTD read deassert failure invalidates state",
         rtdReadDeassertFailureInvalidatesContinuousAndOneShotState},
        {"cleanup resynchronizes ambiguous one-shot before recovery",
         cleanupResynchronizesAmbiguousOneShotBeforeRecovery},
        {"valid one-shot frame dropped on restore failure",
         validOneShotFrameDroppedWhenIdleRestoreFails},
        {"late one-shot idle restore is transactional",
         lateOneShotIdleRestoreSuppressesOutputAndTimestamp},
        {"faulted sample validity", faultedFrameCommitsOnlyFrameAndFaultFields},
        {"immediate elapsed read consumes exactly once",
         immediateContinuousReadDoesNotRelatchConsumedElapsedSample},
        {"early immediate read preserves both horizons",
         immediateReadMustRespectBothDeadlines},
        {"bounded wait accepts equal fresh code",
         boundedWaitCanReturnAnEqualButFreshCode},
        {"committed timeout uses post-transfer guard",
         committedTimeoutUsesPostTransferGuard},
        {"pre-transfer failure leaves result pending",
         preTransferFailurePreservesPendingResult},
        {"uncertain continuous RTD read requires explicit recovery",
         uncertainContinuousReadRequiresRecovery},
        {"rejected frames consume elapsed readiness",
         rejectedFramesStillConsumeAConversion},
        {"elapsed guard retires across wrap and long service",
         elapsedGuardSurvivesWrapAndRetiresWhileUnread},
        {"recovery rollback preserves guard and restart resets timing",
         recoveryRollbackPreservesGuardAndRestartResetsTiming},
        {"late D2 observation without conversions 60 Hz",
         lateD2EstimatesWithoutConversions<MAX31865Filter::Hz60>},
        {"late D2 observation without conversions 50 Hz",
         lateD2EstimatesWithoutConversions<MAX31865Filter::Hz50>},
        {"explicit D2 observation freezes elapsed accounting 60 Hz",
         explicitD2ObservationSuspendsElapsedAccounting<MAX31865Filter::Hz60>},
        {"explicit D2 observation freezes elapsed accounting 50 Hz",
         explicitD2ObservationSuspendsElapsedAccounting<MAX31865Filter::Hz50>},
        {"late D2 observation preserves pre-halt overruns",
         lateD2ObservationPreservesPreHaltOverruns},
        {"D2 bookkeeping honors status deadline",
         d2BookkeepingHonorsTheStatusReadDeadline},
        {"D2 readiness accounts through bus wait",
         d2ReadinessIncludesTimeSpentWaitingForTheBus},
        {"consumed D2 frame preserves halt and resume",
         consumedD2FrameCannotHideHaltOrResume},
        {"no-DRDY D2 one-shot quarantine",
         d2HaltsNoDrdyOneShotUntilClearAndFreshHorizon},
        {"wired D2 one-shot recovery",
         d2HaltsWiredOneShotButStopRemainsRecoverable},
        {"recover lost wired one-shot with defaults",
         recoverLostWiredOneShot<false>},
        {"recover lost wired one-shot with custom settings",
         recoverLostWiredOneShot<true>},
        {"early reset with undefined threshold bits",
         recoverBeforeConversionMaximumIgnoresUndefinedThresholdBits},
        {"recovery requires the complete power-on image",
         recoveryRequiresCompletePowerOnImage},
        {"recovery keeps a running one-shot", recoveryRetainsRunningOneShot<false>},
        {"reset before trigger keeps a running one-shot",
         recoveryRetainsRunningOneShot<true>},
        {"one bad CONFIG read keeps a running one-shot armed",
         singleBadConfigReadKeepsRunningOneShot},
        {"recovery waits for a D2-halted one-shot",
         recoveryWaitsForD2HaltedOneShot},
        {"one bad CONFIG read cannot leak a resumed result",
         singleBadConfigReadCannotLeakResumedResult},
        {"D2 can reassert after reset recovery",
         recoveryAfterResetAllowsD2ToReassert},
        {"stuck SPI response cannot prove reset", stuckSpiResponseCannotProveReset},
        {"second reset image must also match", secondResetImageMustAlsoMatch},
        {"failed reset image read keeps one-shot armed",
         failedResetImageReadKeepsArm},
        {"failed verification after reset disarms",
         failedRecoveryAfterResetCannotRestoreArm<false>},
        {"lock timeout after reset evidence disarms",
         failedRecoveryAfterResetCannotRestoreArm<true>},
        {"reset image read shares the recovery deadline",
         resetImageReadSharesRecoveryDeadline},
        {"second reset image uses the remaining deadline",
         secondResetImageUsesRemainingDeadline},
        {"unchanged recovery frames without DRDY or with uncertain command",
         recoverySkipsResetCheckWithoutDrdyOrCertainCommand},
        {"D2 halts elapsed continuous overrun estimates",
         d2ObservationKeepsNoDrdyContinuousOverrunsHalted},
        {"RTD fault evidence survives status-read failure",
         faultBitObservationSurvivesFaultStatusTransferFailure},
        {"uncertain one-shot transfer recovers with high DRDY",
         uncertainOneShotTransferFailureWithHighDrdyCanRecover},
        {"one-shot starts at the late chip select edge",
         oneShotStartsAtTheLateChipSelectEdge},
        {"unreported restart in continuous mode",
         unreportedChipRestartInContinuousModeGivesNoValue},
        {"missing chip ends the trust", missingChipEndsTheTrust},
        {"restart without DRDY ends the trust", restartWithoutDrdyEndsTheTrust},
        {"restart with a voltage fault ends the trust",
         restartWithVoltageFaultEndsTheTrust},
        {"failed comparison of a one-shot ends in Fault",
         failedComparisonOfAOneShotEndsInFault},
        {"shorted sensor keeps its fault", shortedSensorKeepsItsFault},
        {"good chip keeps the trust with idle line answers",
         goodChipKeepsTheTrustWithIdleLineAnswers},
        {"failed one-shot discard remains recoverable",
         failedOneShotDiscardClearsFreshnessAndRecoveryRestoresIdle},
        {"every fault status read counts once",
         everyFaultStatusReadCountsOnce},
        {"stop that cannot restore idle ends in Fault",
         stopThatCannotRestoreIdleEndsInFault},
        {"waits last whole clock steps plus one",
         waitsLastWholeClockStepsPlusOne},
        {"conversion wait survives clock corrections",
         conversionWaitSurvivesClockCorrections},
        {"late calls still end the wait", lateCallsStillEndTheWait},
        {"DRDY that stays high ends the wait", drdyThatStaysHighEndsTheWait},
        {"DRDY timeout holds when the clock wraps",
         drdyTimeoutHoldsWhenTheClockWraps},
        {"working DRDY never times out", workingDrdyNeverTimesOut},
        {"immediate read leaves the DRDY limit",
         immediateReadLeavesTheDrdyLimit},
        {"immediate read ends an earlier DRDY timeout",
         immediateReadEndsAnEarlierDrdyTimeout},
        {"pause after the pin read is no DRDY timeout",
         pauseAfterThePinReadIsNoDrdyTimeout},
        {"voltage fault hides the DRDY timeout",
         voltageFaultHidesTheDrdyTimeout},
        {"stop after a DRDY timeout checks the settings",
         stopAfterADrdyTimeoutChecksTheSettings},
        {"stop after a DRDY timeout keeps errors and new faults",
         stopAfterADrdyTimeoutKeepsErrorsAndNewFaults},
        {"later timeout keeps the earlier error",
         laterTimeoutKeepsTheEarlierError},
        {"sample vectors", sampleVectorsGiveEachConversionOnce},
        {"immediate read marks a sample that may be old",
         immediateReadMarksASampleThatMayBeOld},
        {"elapsed guard and half-range service",
         elapsedReadinessGuardAndHalfRangeServiceAreExplicit},
        {"elapsed readiness SPI proof restores health",
         elapsedReadinessSpiProofRecoversTransportHealth},
        {"SPI-backed NoData restores health",
         spiBackedNoDataClearsFailureStreakWithoutBecomingFailure}};
    return runTests(tests, sizeof(tests) / sizeof(tests[0]));
}
