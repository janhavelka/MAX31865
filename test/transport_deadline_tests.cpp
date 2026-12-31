#include "support/DriverFixture.h"
#include "support/TestHarness.h"

#include <initializer_list>
#include <string.h>

using namespace max31865_test;

namespace {

bool writeRawConfig(
    ScriptedMax31865Transport &scripted,
    uint8_t value)
{
    const uint8_t tx[2] = {
        static_cast<uint8_t>(
            max31865_cmd::WRITE_BIT | max31865_cmd::REG_CONFIG),
        value};
    uint8_t rx[2]{};
    if (!scripted.setChipSelect(true).ok())
    {
        return false;
    }
    const MAX31865Status transfer = scripted.transfer(
        tx, rx, sizeof(tx), 100U);
    const MAX31865Status deasserted = scripted.setChipSelect(false);
    return transfer.ok() && deasserted.ok();
}

bool isWrite(const TransportEvent &event)
{
    return event.kind == EventKind::Transfer &&
        (event.tx[0] & max31865_cmd::WRITE_BIT) != 0U;
}

uint32_t writeFrameCount(const ScriptedMax31865Transport &scripted)
{
    uint32_t count = 0U;
    for (size_t index = 0U; index < scripted.eventCount(); ++index)
    {
        count += isWrite(scripted.event(index)) ? 1U : 0U;
    }
    return count;
}

// Clock that gives fixed readings one after another, then the last one.
// Without a list it is the clock of the scripted transport.
struct ClockReadings
{
    const uint32_t *values;
    size_t count;
    size_t used;
};
ClockReadings gClockReadings{};

uint32_t listedNowMs(void *user)
{
    ClockReadings &list = gClockReadings;
    if (list.values == nullptr)
    {
        return static_cast<ScriptedMax31865Transport *>(user)->nowMs();
    }
    const size_t index = list.used < list.count ? list.used : list.count - 1U;
    ++list.used;
    return list.values[index];
}

bool constructorAndEndAreZeroIoAndFullyResetState()
{
    DriverFixture fixture;
    const MAX31865Health initial = fixture.driver.health();
    CHECK_EQ(MAX31865State::Uninitialized, initial.state);
    CHECK_EQ(MAX31865DriverState::UNINIT, initial.driverState);
    CHECK(!initial.online);
    CHECK(!initial.configurationKnown);
    CHECK_EQ(5U, initial.offlineThreshold);
    CHECK_EQ(0U, initial.consecutiveFailures);
    CHECK_EQ(0U, initial.trackedSuccessCount);
    CHECK_EQ(0U, initial.trackedFailureCount);
    CHECK(initial.lastOperation.ok());
    CHECK_EQ(250U, fixture.driver.defaultOperationTimeoutMs());
    CHECK_EQ(max31865_cmd::SINGLE_CONVERSION_60HZ_MS,
             fixture.driver.singleConversionTimeMs());
    CHECK_EQ(max31865_cmd::CONTINUOUS_CONVERSION_60HZ_MS,
             fixture.driver.continuousConversionTimeMs());
    CHECK_EQ(2050U, fixture.driver.biasSettleTimeUs());

    MAX31865Settings settings{};
    CHECK_EQ(MAX31865Error::NotInitialized,
             fixture.driver.readConfiguration(settings, 10U).code);
    CHECK_EQ(MAX31865DriverState::UNINIT, fixture.driver.health().driverState);

    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::NotInitialized,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 10U)
                 .code);
    CHECK_EQ(0xA5U, output);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    fixture.driver.tick(123U);
    fixture.driver.end();
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK_EQ(MAX31865State::Uninitialized, fixture.driver.state());
    CHECK(fixture.driver.lastOperationStatus().ok());
    return true;
}

bool invalidBeginConfigurationsPerformNoCallbacks()
{
    {
        DriverFixture fixture;
        fixture.config.transport.transfer = nullptr;
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
        CHECK_EQ(MAX31865State::Uninitialized, fixture.driver.state());
    }
    {
        DriverFixture fixture;
        fixture.config.transport.unlockBus = nullptr;
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    {
        DriverFixture fixture;
        fixture.config.transport.readPin = nullptr;
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig.thresholds = {100U, 99U};
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    {
        DriverFixture fixture;
        fixture.config.rtd.referenceResistorOhms = 349.0F;
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    {
        DriverFixture fixture;
        fixture.config.defaultOperationTimeoutMs = 0U;
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    {
        DriverFixture fixture;
        fixture.config.offlineThreshold = 0U;
        CHECK_EQ(MAX31865Error::InvalidArgument, fixture.begin().code);
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    return true;
}

bool publicPreconditionsAreCallbackFreeAndPreserveOutputs()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();

    const MAX31865Health baseline = fixture.driver.health();
    MAX31865DeviceConfig invalid = max31865DefaultDeviceConfig();
    invalid.thresholds = {100U, 99U};
    uint32_t clockCalls = fixture.scripted.nowMsCallCount();
    CHECK_EQ(
        MAX31865Error::InvalidArgument,
        fixture.driver.applyConfiguration(invalid, 100U).code);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());

    uint8_t registerValue = 0xA5U;
    clockCalls = fixture.scripted.nowMsCallCount();
    CHECK_EQ(
        MAX31865Error::RegisterAddressInvalid,
        fixture.driver.readRegister(0xFFU, registerValue, 100U).code);
    CHECK_EQ(0xA5U, registerValue);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());

    MAX31865Sample sample{};
    memset(&sample, 0xA5, sizeof(sample));
    const MAX31865Sample sampleBefore = sample;
    clockCalls = fixture.scripted.nowMsCallCount();
    CHECK_EQ(
        MAX31865Error::InvalidState,
        fixture.driver.readSingle(sample, 100U).code);
    CHECK(memcmp(&sample, &sampleBefore, sizeof(sample)) == 0);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());

    MAX31865DeviceInfo info{};
    memset(&info, 0xA5, sizeof(info));
    const MAX31865DeviceInfo infoBefore = info;
    clockCalls = fixture.scripted.nowMsCallCount();
    CHECK_EQ(
        MAX31865Error::InvalidArgument,
        fixture.driver.probe(info, 0U).code);
    CHECK(memcmp(&info, &infoBefore, sizeof(info)) == 0);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());

    clockCalls = fixture.scripted.nowMsCallCount();
    CHECK_EQ(MAX31865Error::InvalidArgument, fixture.driver.recover(0U).code);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());

    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(baseline.trackedSuccessCount, after.trackedSuccessCount);
    CHECK_EQ(baseline.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(baseline.consecutiveFailures, after.consecutiveFailures);
    CHECK_EQ(baseline.hasLastOkMs, after.hasLastOkMs);
    CHECK_EQ(baseline.lastOkMs, after.lastOkMs);
    CHECK_EQ(baseline.hasLastErrorMs, after.hasLastErrorMs);
    CHECK_EQ(baseline.lastErrorMs, after.lastErrorMs);
    return true;
}

bool powerReadyFailureDoesNotCreateAProtocolOperation()
{
    DriverFixture fixture;
    fixture.config.powerReadyDelayMs = 5U;
    fixture.scripted.setSleepAdvancesTime(false);
    CHECK_EQ(0U, fixture.scripted.nowMsCallCount());
    CHECK_EQ(MAX31865Error::TimingUnavailable, fixture.begin().code);
    CHECK_EQ(2U, fixture.scripted.nowMsCallCount());
    CHECK_EQ(1U, fixture.scripted.eventCount());
    CHECK_EQ(EventKind::SleepMs, fixture.scripted.event(0U).kind);
    CHECK_EQ(0U, fixture.driver.health().trackedFailureCount);
    return true;
}

bool healthTimestampsUseTheCapturedOperationStart()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());

    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    fixture.scripted.setTimeUs(123000ULL);
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::Transfer,
        1U,
        7000U)));
    uint8_t value = 0U;
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              value,
              50U)
              .ok());
    MAX31865Health health = fixture.driver.health();
    CHECK(health.hasLastOkMs);
    CHECK_EQ(123U, health.lastOkMs);
    CHECK(fixture.scripted.timeUs() >= 130000ULL);

    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    fixture.scripted.setTimeUs(200000ULL);
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        1U,
        MAX31865Error::SpiTransferFailed,
        FailureEffect::NotApplied,
        5000U)));
    CHECK_EQ(
        MAX31865Error::SpiTransferFailed,
        fixture.driver.readRegister(
            max31865_cmd::REG_CONFIG,
            value,
            50U)
            .code);
    health = fixture.driver.health();
    CHECK(health.hasLastErrorMs);
    CHECK_EQ(200U, health.lastErrorMs);
    CHECK(fixture.scripted.timeUs() >= 205000ULL);
    return true;
}

bool successfulBeginAppliesAndVerifiesCompleteImage()
{
    DriverFixture fixture;
    fixture.config.initialDeviceConfig.wireMode = MAX31865WireMode::ThreeWire;
    fixture.config.initialDeviceConfig.filter = MAX31865Filter::Hz50;
    fixture.config.initialDeviceConfig.biasEnabled = true;
    fixture.config.initialDeviceConfig.thresholds = {123U, 30000U};
    fixture.config.defaultOperationTimeoutMs = 200U;
    fixture.config.offlineThreshold = 3U;
    CHECK(fixture.begin().ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865DriverState::READY, health.driverState);
    CHECK(health.online);
    CHECK(health.configurationKnown);
    CHECK_EQ(3U, health.offlineThreshold);
    CHECK_EQ(1U, health.trackedSuccessCount);
    CHECK_EQ(0U, health.trackedFailureCount);
    CHECK(health.hasLastOkMs);
    CHECK_EQ(200U, fixture.driver.defaultOperationTimeoutMs());
    CHECK_EQ(static_cast<uint8_t>(
                 max31865_cmd::CONFIG_BIAS |
                 max31865_cmd::CONFIG_3WIRE |
                 max31865_cmd::CONFIG_FILTER_50HZ),
             fixture.scripted.device().registerValue(
                 max31865_cmd::REG_CONFIG));

    uint8_t highBytes[2] = {};
    uint8_t lowBytes[2] = {};
    CHECK(max31865EncodeThreshold(30000U, highBytes).ok());
    CHECK(max31865EncodeThreshold(123U, lowBytes).ok());
    CHECK_EQ(highBytes[0], fixture.scripted.device().registerValue(
                               max31865_cmd::REG_HIGH_FAULT_MSB));
    CHECK_EQ(highBytes[1], fixture.scripted.device().registerValue(
                               max31865_cmd::REG_HIGH_FAULT_LSB));
    CHECK_EQ(lowBytes[0], fixture.scripted.device().registerValue(
                              max31865_cmd::REG_LOW_FAULT_MSB));
    CHECK_EQ(lowBytes[1], fixture.scripted.device().registerValue(
                              max31865_cmd::REG_LOW_FAULT_LSB));

    fixture.scripted.resetLog();
    CHECK_EQ(MAX31865Error::InvalidState, fixture.begin().code);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    fixture.driver.end();
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK_EQ(MAX31865State::Uninitialized, fixture.driver.state());
    return true;
}

bool unusedDrdyCallbackIsAcceptedWhenCapabilityIsFalse()
{
    DriverFixture fixture;
    fixture.config.transport.capabilities.hasDrdy = false;
    CHECK(fixture.config.transport.readPin != nullptr);
    CHECK(fixture.begin().ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    return true;
}

bool cachedNoConversionReadinessIsCallbackFree()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    const uint32_t clockCalls = fixture.scripted.nowMsCallCount();
    const MAX31865Health before = fixture.driver.health();
    bool ready = true;
    CHECK(fixture.driver.dataReady(ready, 20U).ok());
    CHECK(!ready);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.trackedSuccessCount, after.trackedSuccessCount);
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(before.consecutiveFailures, after.consecutiveFailures);
    CHECK_EQ(before.lastOkMs, after.lastOkMs);
    CHECK_EQ(before.lastErrorMs, after.lastErrorMs);

    MAX31865Sample sample{};
    memset(&sample, 0xA5, sizeof(sample));
    const MAX31865Sample sampleBefore = sample;
    const uint32_t noDataBefore = after.noDataCount;
    CHECK_EQ(MAX31865Error::NoData,
             fixture.driver.poll(sample, 20U).code);
    CHECK(memcmp(&sample, &sampleBefore, sizeof(sample)) == 0);
    CHECK_EQ(clockCalls, fixture.scripted.nowMsCallCount());
    CHECK_EQ(0U, fixture.scripted.eventCount());
    const MAX31865Health afterPoll = fixture.driver.health();
    CHECK_EQ(noDataBefore + 1U, afterPoll.noDataCount);
    CHECK_EQ(before.trackedSuccessCount,
             afterPoll.trackedSuccessCount);
    CHECK_EQ(before.trackedFailureCount,
             afterPoll.trackedFailureCount);
    return true;
}

bool nonadvancingSleepFailsFinitelyAndRestoresIdleState()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.setSleepAdvancesTime(false);
    fixture.scripted.resetLog();
    CHECK_EQ(
        MAX31865Error::TimingUnavailable,
        fixture.driver.startContinuous(20U).code);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.scripted.eventCount() < 64U);
    CHECK_EQ(
        0U,
        static_cast<uint8_t>(
            fixture.scripted.device().registerValue(
                max31865_cmd::REG_CONFIG) &
            (max31865_cmd::CONFIG_AUTO |
             max31865_cmd::CONFIG_ONE_SHOT |
             max31865_cmd::CONFIG_BIAS)));
    CHECK_EQ(0U, fixture.driver.health().trackedFailureCount);
    return true;
}

bool finalDeadlineCheckPreventsLateMillisecondSleep()
{
    uint32_t clockReadsThroughBeforeSleep = 0U;
    {
        DriverFixture reference;
        CHECK(reference.begin().ok());
        reference.scripted.resetLog();
        reference.scripted.setDelayAdvancesTime(false);
        const uint64_t startedUs = reference.scripted.timeUs();
        reference.scripted.setNowMsAdvanceUs(1000U);
        CHECK(reference.driver.startContinuous(500U).ok());

        const size_t sleepIndex = firstEventOfKind(
            reference.scripted,
            EventKind::SleepMs);
        CHECK(sleepIndex < reference.scripted.eventCount());
        const uint64_t elapsedToSleepUs =
            reference.scripted.event(sleepIndex).timeUs - startedUs;
        CHECK_EQ(0ULL, elapsedToSleepUs % 1000ULL);
        clockReadsThroughBeforeSleep = static_cast<uint32_t>(
            elapsedToSleepUs / 1000ULL);
        CHECK(clockReadsThroughBeforeSleep > 1U);
    }

    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    fixture.scripted.setDelayAdvancesTime(false);
    fixture.scripted.setNowMsAdvanceUs(1000U);
    const uint32_t requiredMs =
        (fixture.driver.biasSettleTimeUs() + 999U) / 1000U;
    CHECK(requiredMs > 0U);

    // The first remaining-budget observation leaves requiredMs + 1, while
    // the immediately following beforeSleep observation leaves exactly
    // requiredMs. The latter must prevent sleepMs from starting.
    const uint32_t timeoutMs =
        clockReadsThroughBeforeSleep + requiredMs - 1U;
    CHECK(!fixture.driver.startContinuous(timeoutMs).ok());
    CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::SleepMs));
    CHECK_EQ(1U, fixture.driver.health().operationTimeoutCount);
    return true;
}

bool finalDeadlineCheckPreventsLateSubmillisecondDelay()
{
    uint32_t clockReadsThroughBeforeDelay = 0U;
    {
        DriverFixture reference;
        CHECK(reference.begin().ok());
        CHECK(writeRawConfig(
            reference.scripted,
            static_cast<uint8_t>(
                max31865_cmd::CONFIG_BIAS |
                max31865_cmd::CONFIG_FAULT_CYCLE_MANUAL_1)));
        reference.scripted.resetLog();
        reference.scripted.setDelayAdvancesTime(false);
        const uint64_t startedUs = reference.scripted.timeUs();
        reference.scripted.setNowMsAdvanceUs(1000U);
        CHECK(reference.driver.recover(500U).ok());

        size_t targetIndex = reference.scripted.eventCount();
        for (size_t index = 0U;
             index < reference.scripted.eventCount();
             ++index)
        {
            const TransportEvent &event = reference.scripted.event(index);
            if (event.kind == EventKind::DelayUs &&
                event.argument ==
                    max31865_cmd::MANUAL_FAULT_STEP1_TO_OPEN_US)
            {
                targetIndex = index;
                break;
            }
        }
        CHECK(targetIndex < reference.scripted.eventCount());
        const uint64_t elapsedToDelayUs =
            reference.scripted.event(targetIndex).timeUs - startedUs;
        CHECK_EQ(0ULL, elapsedToDelayUs % 1000ULL);
        clockReadsThroughBeforeDelay = static_cast<uint32_t>(
            elapsedToDelayUs / 1000ULL);
        CHECK(clockReadsThroughBeforeDelay > 1U);
    }

    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(writeRawConfig(
        fixture.scripted,
        static_cast<uint8_t>(
            max31865_cmd::CONFIG_BIAS |
            max31865_cmd::CONFIG_FAULT_CYCLE_MANUAL_1)));
    fixture.scripted.resetLog();
    fixture.scripted.setDelayAdvancesTime(false);
    fixture.scripted.setNowMsAdvanceUs(1000U);

    // A sub-millisecond wait still consumes one rounded deadline millisecond.
    // Leave two milliseconds at the first check and one at beforeSleep.
    CHECK(!fixture.driver.recover(clockReadsThroughBeforeDelay).ok());
    for (size_t index = 0U; index < fixture.scripted.eventCount(); ++index)
    {
        const TransportEvent &event = fixture.scripted.event(index);
        CHECK(event.kind != EventKind::DelayUs ||
              event.argument !=
                  max31865_cmd::MANUAL_FAULT_STEP1_TO_OPEN_US);
    }
    CHECK_EQ(1U, fixture.driver.health().operationTimeoutCount);
    return true;
}

bool runtimeConfigurationIsTypedTransactionalAndStateGuarded()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    MAX31865DeviceConfig desired = max31865DefaultDeviceConfig();
    desired.wireMode = MAX31865WireMode::ThreeWire;
    desired.filter = MAX31865Filter::Hz50;
    desired.biasEnabled = true;
    desired.thresholds = {1000U, 25000U};
    CHECK(fixture.driver.applyConfiguration(desired, 100U).ok());
    CHECK(fixture.scripted.matchingEventCount(EventKind::Transfer) >= 5U);

    MAX31865Settings settings{};
    CHECK(fixture.driver.readConfiguration(settings, 100U).ok());
    CHECK_EQ(MAX31865WireMode::ThreeWire, settings.deviceConfig.wireMode);
    CHECK_EQ(MAX31865Filter::Hz50, settings.deviceConfig.filter);
    CHECK(settings.deviceConfig.biasEnabled);
    CHECK_EQ(1000U, settings.deviceConfig.thresholds.lowCode);
    CHECK_EQ(25000U, settings.deviceConfig.thresholds.highCode);
    CHECK_EQ(MAX31865ConversionMode::NormallyOff, settings.conversionMode);

    fixture.scripted.resetLog();
    desired.thresholds = {300U, 200U};
    CHECK_EQ(MAX31865Error::InvalidArgument,
             fixture.driver.applyConfiguration(desired, 100U).code);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK_EQ(MAX31865DriverState::READY, fixture.driver.health().driverState);
    return true;
}

bool failedBeginRetainsBindingForExplicitRecovery()
{
    DriverFixture fixture;
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        1U,
        MAX31865Error::SpiTransferFailed)));
    CHECK_EQ(MAX31865Error::SpiTransferFailed, fixture.begin().code);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865DriverState::OFFLINE, health.driverState);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(1U, health.spiTransferFailureCount);

    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    CHECK(fixture.driver.recover(200U).ok());
    health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Ready, health.state);
    CHECK_EQ(MAX31865DriverState::READY, health.driverState);
    CHECK_EQ(0U, health.consecutiveFailures);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(1U, health.trackedSuccessCount);
    CHECK(health.configurationKnown);
    return true;
}

bool failureStreakTransitionsDegradedOfflineAndBackToReady()
{
    DriverFixture fixture;
    fixture.config.offlineThreshold = 2U;
    CHECK(fixture.begin().ok());

    for (uint32_t attempt = 1U; attempt <= 2U; ++attempt) {
        fixture.scripted.clearFailures();
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer,
            1U,
            MAX31865Error::SpiTransferFailed)));
        uint8_t output = 0xA5U;
        CHECK_EQ(MAX31865Error::SpiTransferFailed,
                 fixture.driver.readRegister(
                     max31865_cmd::REG_CONFIG,
                     output,
                     20U)
                     .code);
        CHECK_EQ(0xA5U, output);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(attempt, health.trackedFailureCount);
        CHECK_EQ(static_cast<uint8_t>(attempt), health.consecutiveFailures);
        CHECK_EQ(attempt == 1U ? MAX31865DriverState::DEGRADED
                               : MAX31865DriverState::OFFLINE,
                 health.driverState);
    }

    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    uint8_t output = 0xFFU;
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              output,
              20U)
              .ok());
    CHECK_EQ(0U, fixture.driver.health().consecutiveFailures);
    CHECK_EQ(MAX31865DriverState::READY,
             fixture.driver.health().driverState);
    return true;
}

bool probeIsHealthNeutralAndPreservesLastOperation()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    const MAX31865Health before = fixture.driver.health();
    fixture.scripted.device().setRegisterReadOverride(
        max31865_cmd::REG_CONFIG,
        max31865_cmd::CONFIG_BIAS,
        1U);
    MAX31865DeviceInfo info{};
    CHECK_EQ(MAX31865Error::ProbeMismatch, fixture.driver.probe(info).code);
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.trackedSuccessCount, after.trackedSuccessCount);
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(before.spiTransferFailureCount, after.spiTransferFailureCount);
    CHECK_EQ(before.lastOperation.code,
             fixture.driver.lastOperationStatus().code);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    return true;
}

bool failedProbeLosesCsAuthorityWithoutTrackingTheFailure()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert, 1U, MAX31865Error::ChipSelectFailed)));
    const auto before = fixture.driver.health();
    MAX31865DeviceInfo info{};
    info.rawConfig = 0xA5U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed, fixture.driver.probe(info).code);
    CHECK_EQ(0xA5U, info.rawConfig);
    const auto after = fixture.driver.health();
    CHECK_EQ(MAX31865State::Fault, after.state);
    CHECK_EQ(MAX31865DriverState::OFFLINE, after.driverState);
    CHECK(!after.configurationKnown);
    CHECK_EQ(before.chipSelectFailureCount, after.chipSelectFailureCount);
    CHECK_EQ(before.trackedSuccessCount, after.trackedSuccessCount);
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(before.consecutiveFailures, after.consecutiveFailures);
    CHECK_EQ(before.lastOperation.code, fixture.driver.lastOperationStatus().code);
    CHECK(fixture.driver.recover(100U).ok());
    return true;
}

bool oneTransactionHasCanonicalCsLockAndDelayOrdering()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    uint8_t output = 0xFFU;
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              output,
              20U)
              .ok());
    CHECK_EQ(8U, fixture.scripted.eventCount());
    const EventKind expected[] = {
        EventKind::LockBus,
        EventKind::ChipSelectAssert,
        EventKind::DelayUs,
        EventKind::Transfer,
        EventKind::DelayUs,
        EventKind::ChipSelectDeassert,
        EventKind::DelayUs,
        EventKind::UnlockBus};
    for (size_t index = 0U; index < sizeof(expected) / sizeof(expected[0]);
         ++index) {
        CHECK_EQ(expected[index], fixture.scripted.event(index).kind);
    }
    CHECK_EQ(max31865_cmd::CS_SETUP_DELAY_US,
             fixture.scripted.event(2U).argument);
    CHECK_EQ(max31865_cmd::CS_HOLD_DELAY_US,
             fixture.scripted.event(4U).argument);
    CHECK_EQ(max31865_cmd::CS_INACTIVE_DELAY_US,
             fixture.scripted.event(6U).argument);
    CHECK_EQ(2U, fixture.scripted.event(3U).length);
    CHECK_EQ(max31865_cmd::REG_CONFIG,
             fixture.scripted.event(3U).tx[0]);
    CHECK_EQ(0U, fixture.scripted.event(3U).tx[1]);
    CHECK(!fixture.scripted.busLocked());
    CHECK(!fixture.scripted.device().chipSelected());
    return true;
}

bool remainingDeadlineIsPassedToCallbacks()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::LockBus,
        1U,
        4000U)));
    uint8_t output = 0U;
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              output,
              10U)
              .ok());
    const size_t transferIndex = firstEventOfKind(
        fixture.scripted,
        EventKind::Transfer);
    CHECK(transferIndex < fixture.scripted.eventCount());
    CHECK_EQ(6U, fixture.scripted.event(transferIndex).argument);
    CHECK(fixture.scripted.timeUs() >= 4000U);
    CHECK(fixture.scripted.timeUs() < 5000U);
    return true;
}

bool deadlineExpiryAfterLockAlwaysUnlocksWithoutSelecting()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::LockBus,
        1U,
        10000U)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 10U)
                 .code);
    CHECK_EQ(0xA5U, output);
    CHECK_EQ(2U, fixture.scripted.eventCount());
    CHECK_EQ(EventKind::LockBus, fixture.scripted.event(0U).kind);
    CHECK_EQ(EventKind::UnlockBus, fixture.scripted.event(1U).kind);
    CHECK(!fixture.scripted.busLocked());
    CHECK_EQ(1U, fixture.driver.health().operationTimeoutCount);
    return true;
}

bool deadlineExpiryAfterTransferReportsTimeoutNotCleanupFailure()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::Transfer,
        1U,
        10000U)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 10U)
                 .code);
    CHECK_EQ(0xA5U, output);
    CHECK_EQ(1U,
             fixture.scripted.matchingEventCount(
                 EventKind::ChipSelectDeassert));
    CHECK_EQ(1U,
             fixture.scripted.matchingEventCount(EventKind::UnlockBus));
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool zeroTimeoutAllowsOneClockAdvancingImmediateFrame()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    fixture.scripted.setNowMsAdvanceUs(2000U);
    const uint64_t startUs = fixture.scripted.timeUs();

    uint8_t output = 0xA5U;
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              output,
              0U)
              .ok());
    CHECK_EQ(
        fixture.scripted.device().registerValue(max31865_cmd::REG_CONFIG),
        output);
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    CHECK_EQ(1U,
             fixture.scripted.matchingEventCount(EventKind::LockBus));
    CHECK_EQ(1U,
             fixture.scripted.matchingEventCount(EventKind::Transfer));
    for (size_t index = 0U; index < fixture.scripted.eventCount(); ++index)
    {
        const TransportEvent &event = fixture.scripted.event(index);
        if (event.kind == EventKind::LockBus ||
            event.kind == EventKind::Transfer)
        {
            CHECK_EQ(0U, event.argument);
        }
    }
    // Only makeOperation() captures nowMs. Neither the zero-budget
    // remaining-time sentinel nor finishOperation() samples the clock.
    CHECK_EQ(
        startUs + 2000U + max31865_cmd::CS_SETUP_DELAY_US +
            max31865_cmd::CS_HOLD_DELAY_US +
            max31865_cmd::CS_INACTIVE_DELAY_US,
        fixture.scripted.timeUs());
    CHECK_EQ(0U, fixture.driver.health().operationTimeoutCount);
    return true;
}

bool zeroTimeoutReadSingleChecksOnceWithoutSleeping()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.resetLog();

    MAX31865Sample output{};
    memset(&output, 0xA5, sizeof(output));
    const MAX31865Sample before = output;
    const MAX31865Health healthBefore = fixture.driver.health();
    CHECK_EQ(
        MAX31865Error::NoData,
        fixture.driver.readSingle(output, 0U).code);
    CHECK(memcmp(&output, &before, sizeof(output)) == 0);
    CHECK_EQ(1U,
             fixture.scripted.matchingEventCount(EventKind::ReadDrdy));
    CHECK_EQ(0U,
             fixture.scripted.matchingEventCount(EventKind::SleepMs));
    CHECK_EQ(0U,
             fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK_EQ(MAX31865State::Converting, fixture.driver.state());

    const MAX31865Health healthAfter = fixture.driver.health();
    CHECK_EQ(healthBefore.noDataCount + 1U, healthAfter.noDataCount);
    CHECK_EQ(healthBefore.trackedFailureCount,
             healthAfter.trackedFailureCount);
    CHECK_EQ(healthBefore.drdyTimeoutCount, healthAfter.drdyTimeoutCount);
    CHECK_EQ(healthBefore.operationTimeoutCount,
             healthAfter.operationTimeoutCount);
    CHECK(fixture.driver.stop(100U).ok());
    return true;
}

bool expiredOperationInvokesNoNewBusCallback()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    // Advance one millisecond on each deadline-clock observation. makeOperation
    // captures the first value; openSession's entry check observes expiry.
    fixture.scripted.setNowMsAdvanceUs(1000U);
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 1U)
                 .code);
    CHECK_EQ(0xA5U, output);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK_EQ(1U, fixture.driver.health().operationTimeoutCount);
    return true;
}

bool deadlineExpiryAfterCsAssertionSkipsSetupAndTransferButCleansUp()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::ChipSelectAssert,
        1U,
        10000U)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 10U)
                 .code);
    CHECK_EQ(0xA5U, output);
    const EventKind expected[] = {
        EventKind::LockBus,
        EventKind::ChipSelectAssert,
        EventKind::DelayUs,
        EventKind::ChipSelectDeassert,
        EventKind::DelayUs,
        EventKind::UnlockBus};
    CHECK_EQ(sizeof(expected) / sizeof(expected[0]),
             fixture.scripted.eventCount());
    for (size_t index = 0U; index < sizeof(expected) / sizeof(expected[0]);
         ++index)
    {
        CHECK_EQ(expected[index], fixture.scripted.event(index).kind);
    }
    CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool cleanupPhaseDeadlineMatrixIsBoundedAndTransactional()
{
    struct Phase
    {
        EventKind kind;
        uint32_t ordinal;
    };
    const Phase phases[] = {
        {EventKind::DelayUs, 2U},
        {EventKind::ChipSelectDeassert, 1U},
        {EventKind::DelayUs, 3U},
        {EventKind::UnlockBus, 1U}};
    for (const Phase &phase : phases)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeTimedSuccess(
            phase.kind,
            phase.ordinal,
            10000U)));
        uint8_t output = 0xA5U;
        CHECK_EQ(MAX31865Error::OperationTimeout,
                 fixture.driver.readRegister(
                     max31865_cmd::REG_CONFIG,
                     output,
                     10U)
                     .code);
        CHECK_EQ(0xA5U, output);
        CHECK_EQ(1U,
                 fixture.scripted.matchingEventCount(
                     EventKind::ChipSelectDeassert));
        CHECK_EQ(1U,
                 fixture.scripted.matchingEventCount(EventKind::UnlockBus));
        CHECK(!fixture.scripted.device().chipSelected());
        CHECK(!fixture.scripted.busLocked());
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(1U, health.operationTimeoutCount);
        CHECK_EQ(MAX31865State::Ready, health.state);
        CHECK(health.configurationKnown);
    }
    return true;
}

bool cleanupTimeoutKeepsTheEarlierErrorAndCounts()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        1U,
        MAX31865Error::SpiTransferFailed)));
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::DelayUs,
        2U,
        10000U)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 10U)
                 .code);
    CHECK_EQ(0xA5U, output);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.spiTransferFailureCount);
    CHECK_EQ(1U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(MAX31865State::Ready, health.state);
    CHECK(health.configurationKnown);
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool cleanupFailureRetainsEarlierDeadlineObservation()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::DelayUs,
        2U,
        10000U)));
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 10U)
                 .code);
    CHECK_EQ(0xA5U, output);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.chipSelectFailureCount);
    CHECK_EQ(1U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK(fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool timedLockFailuresStayTheResultAndCountTheTimeout()
{
    const MAX31865Error failures[] = {
        MAX31865Error::BusLockTimeout,
        MAX31865Error::BusLockFailed};
    for (MAX31865Error failure : failures)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            failure,
            FailureEffect::NotApplied,
            10000U)));
        uint8_t output = 0xA5U;
        CHECK_EQ(failure,
                 fixture.driver.readRegister(
                     max31865_cmd::REG_CONFIG,
                     output,
                     10U)
                     .code);
        CHECK_EQ(0xA5U, output);
        CHECK_EQ(1U, fixture.scripted.eventCount());
        CHECK_EQ(EventKind::LockBus, fixture.scripted.event(0U).kind);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(failure == MAX31865Error::BusLockTimeout ? 1U : 0U,
                 health.busLockTimeoutCount);
        CHECK_EQ(failure == MAX31865Error::BusLockFailed ? 1U : 0U,
                 health.busLockFailureCount);
        CHECK_EQ(1U, health.operationTimeoutCount);
        CHECK_EQ(0U, health.trackedFailureCount);
        CHECK_EQ(MAX31865State::Ready, health.state);
        CHECK(health.configurationKnown);
    }

    // The same for a chip select that fails late.
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectAssert,
        1U,
        MAX31865Error::ChipSelectFailed,
        FailureEffect::NotApplied,
        10000U)));
    uint8_t output = 0U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG, output, 10U).code);
    CHECK_EQ(1U, fixture.driver.health().operationTimeoutCount);
    return true;
}

bool timedSynchronizationLockFailureStaysTheResult()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    const MAX31865Health before = fixture.driver.health();
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::LockBus,
        1U,
        MAX31865Error::BusLockFailed,
        FailureEffect::NotApplied,
        100000U)));
    CHECK_EQ(MAX31865Error::BusLockFailed,
             fixture.driver.recover(100U).code);
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.busLockFailureCount + 1U,
             after.busLockFailureCount);
    CHECK_EQ(before.operationTimeoutCount + 1U,
             after.operationTimeoutCount);
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(MAX31865State::Ready, after.state);
    CHECK(after.configurationKnown);
    CHECK_EQ(1U, fixture.scripted.eventCount());
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool timedSynchronizationLockSuccessStillDeassertsUncertainChipSelect()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed,
        FailureEffect::NotApplied)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 20U)
                 .code);
    CHECK_EQ(0xA5U, output);
    CHECK(fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());

    const MAX31865Health before = fixture.driver.health();
    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::LockBus,
        1U,
        10000U)));
    CHECK_EQ(MAX31865Error::OperationTimeout,
             fixture.driver.recover(10U).code);

    const EventKind expected[] = {
        EventKind::LockBus,
        EventKind::ChipSelectDeassert,
        EventKind::DelayUs,
        EventKind::UnlockBus};
    CHECK_EQ(sizeof(expected) / sizeof(expected[0]),
             fixture.scripted.eventCount());
    for (size_t index = 0U; index < sizeof(expected) / sizeof(expected[0]);
         ++index)
    {
        CHECK_EQ(expected[index], fixture.scripted.event(index).kind);
    }
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());

    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.chipSelectFailureCount,
             after.chipSelectFailureCount);
    CHECK_EQ(before.operationTimeoutCount + 1U,
             after.operationTimeoutCount);
    CHECK_EQ(before.trackedFailureCount + 1U,
             after.trackedFailureCount);
    return true;
}

bool timedSynchronizationDeassertFailureRetainsSafetyStatus()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed,
        FailureEffect::NotApplied)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 20U)
                 .code);
    CHECK_EQ(0xA5U, output);
    CHECK(fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());

    const MAX31865Health before = fixture.driver.health();
    fixture.scripted.clearFailures();
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::LockBus,
        1U,
        10000U)));
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed,
        FailureEffect::NotApplied)));
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.recover(10U).code);

    const EventKind expected[] = {
        EventKind::LockBus,
        EventKind::ChipSelectDeassert,
        EventKind::UnlockBus};
    CHECK_EQ(sizeof(expected) / sizeof(expected[0]),
             fixture.scripted.eventCount());
    for (size_t index = 0U; index < sizeof(expected) / sizeof(expected[0]);
         ++index)
    {
        CHECK_EQ(expected[index], fixture.scripted.event(index).kind);
    }
    CHECK(fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());

    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.chipSelectFailureCount + 1U,
             after.chipSelectFailureCount);
    CHECK_EQ(before.operationTimeoutCount + 1U,
             after.operationTimeoutCount);
    CHECK_EQ(before.trackedFailureCount + 1U,
             after.trackedFailureCount);
    CHECK_EQ(MAX31865State::Fault, after.state);
    CHECK(!after.configurationKnown);
    return true;
}

bool timedSafetyCleanupFailureRetainsDeadlineProvenance()
{
    for (uint8_t phase = 0U; phase < 2U; ++phase)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ChipSelectDeassert,
            1U,
            MAX31865Error::ChipSelectFailed,
            FailureEffect::NotApplied,
            phase == 0U ? 10000U : 0U)));
        if (phase == 1U)
        {
            CHECK(fixture.scripted.addFailure(makeTimedSuccess(
                EventKind::UnlockBus,
                1U,
                10000U)));
        }
        uint8_t output = 0xA5U;
        CHECK_EQ(MAX31865Error::ChipSelectFailed,
                 fixture.driver.readRegister(
                     max31865_cmd::REG_CONFIG,
                     output,
                     10U)
                     .code);
        CHECK_EQ(0xA5U, output);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(1U, health.chipSelectFailureCount);
        CHECK_EQ(1U, health.operationTimeoutCount);
        CHECK_EQ(1U, health.trackedFailureCount);
        CHECK_EQ(MAX31865State::Fault, health.state);
        CHECK(!health.configurationKnown);
        CHECK(fixture.scripted.device().chipSelected());
        CHECK(!fixture.scripted.busLocked());
    }
    return true;
}

bool failedAppliedCsAssertionIsDeassertedBeforeUnlock()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectAssert,
        1U,
        MAX31865Error::ChipSelectFailed,
        FailureEffect::Applied)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 20U)
                 .code);
    CHECK_EQ(0xA5U, output);
    const EventKind expected[] = {
        EventKind::LockBus,
        EventKind::ChipSelectAssert,
        EventKind::DelayUs,
        EventKind::ChipSelectDeassert,
        EventKind::DelayUs,
        EventKind::UnlockBus};
    CHECK_EQ(sizeof(expected) / sizeof(expected[0]),
             fixture.scripted.eventCount());
    for (size_t index = 0U; index < sizeof(expected) / sizeof(expected[0]);
         ++index)
    {
        CHECK_EQ(expected[index], fixture.scripted.event(index).kind);
    }
    CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.chipSelectFailureCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(MAX31865State::Fault, health.state);
    return true;
}

bool actionFreeCsAssertInvalidStateDoesNotCreateHiddenUncertainty()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectAssert,
        1U,
        MAX31865Error::InvalidState)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::InvalidState,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 20U)
                 .code);
    CHECK_EQ(0xA5U, output);

    fixture.scripted.resetLog();
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              output,
              20U)
              .ok());
    CHECK_EQ(8U, fixture.scripted.eventCount());
    CHECK_EQ(EventKind::LockBus, fixture.scripted.event(0U).kind);
    CHECK_EQ(EventKind::ChipSelectAssert, fixture.scripted.event(1U).kind);
    CHECK_EQ(1U,
             fixture.scripted.matchingEventCount(EventKind::ChipSelectDeassert));
    CHECK_EQ(1U, fixture.scripted.matchingEventCount(EventKind::UnlockBus));
    return true;
}

bool baselineCsDeassertInvalidStateRemainsAnUntrackedPrecondition()
{
    {
        DriverFixture fixture;
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ChipSelectDeassert,
            1U,
            MAX31865Error::InvalidState)));
        CHECK_EQ(MAX31865Error::InvalidState, fixture.begin().code);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(0U, health.chipSelectFailureCount);
        CHECK_EQ(0U, health.trackedFailureCount);
        CHECK_EQ(MAX31865State::Fault, health.state);
        CHECK_EQ(3U, fixture.scripted.eventCount());
        CHECK_EQ(EventKind::LockBus, fixture.scripted.event(0U).kind);
        CHECK_EQ(EventKind::ChipSelectDeassert,
                 fixture.scripted.event(1U).kind);
        CHECK_EQ(EventKind::UnlockBus, fixture.scripted.event(2U).kind);
        CHECK(!fixture.scripted.busLocked());
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        const MAX31865Health before = fixture.driver.health();
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ChipSelectDeassert,
            1U,
            MAX31865Error::InvalidState)));
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.recover(100U).code);
        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, after.state);
        CHECK(after.configurationKnown);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.chipSelectFailureCount,
                 after.chipSelectFailureCount);
        CHECK_EQ(3U, fixture.scripted.eventCount());
        CHECK(!fixture.scripted.busLocked());
    }
    return true;
}

bool uncertainCsDeassertInvalidStateIsATrackedFramingFailure()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed)));
    uint8_t output = 0xA5U;
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(
                 max31865_cmd::REG_CONFIG,
                 output,
                 20U)
                 .code);
    CHECK(fixture.scripted.device().chipSelected());
    const MAX31865Health before = fixture.driver.health();

    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::InvalidState,
        FailureEffect::NotApplied,
        100000U)));
    const MAX31865Status status = fixture.driver.recover(100U);
    CHECK_EQ(MAX31865Error::ChipSelectFailed, status.code);
    CHECK_EQ(static_cast<int32_t>(MAX31865Error::InvalidState),
             status.detail);
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.chipSelectFailureCount + 1U,
             after.chipSelectFailureCount);
    CHECK_EQ(before.trackedFailureCount + 1U,
             after.trackedFailureCount);
    CHECK_EQ(before.operationTimeoutCount + 1U,
             after.operationTimeoutCount);
    CHECK_EQ(MAX31865State::Fault, after.state);
    CHECK(!after.configurationKnown);
    CHECK(fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    CHECK_EQ(3U, fixture.scripted.eventCount());
    return true;
}

bool callbackErrorsAreNormalizedByTransportRole()
{
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            MAX31865Error::SpiTransferFailed)));
        uint8_t output = 0U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::BusLockFailed, status.code);
        CHECK_EQ(static_cast<int32_t>(MAX31865Error::SpiTransferFailed),
                 status.detail);
        CHECK(strcmp("bus lock callback failed", status.msg) == 0);
        CHECK_EQ(1U, fixture.driver.health().busLockFailureCount);
    }
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer,
            1U,
            MAX31865Error::GpioFailed)));
        uint8_t output = 0U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::SpiTransferFailed, status.code);
        CHECK_EQ(static_cast<int32_t>(MAX31865Error::GpioFailed),
                 status.detail);
        CHECK(strcmp("SPI transfer callback failed", status.msg) == 0);
        CHECK_EQ(1U, fixture.driver.health().spiTransferFailureCount);
    }
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::ChipSelectAssert,
            1U,
            MAX31865Error::GpioFailed)));
        uint8_t output = 0U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::ChipSelectFailed, status.code);
        CHECK_EQ(static_cast<int32_t>(MAX31865Error::GpioFailed),
                 status.detail);
        CHECK(strcmp("chip-select callback failed", status.msg) == 0);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK_EQ(1U, fixture.driver.health().chipSelectFailureCount);
    }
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
        const MAX31865Status status = fixture.driver.dataReady(ready);
        CHECK_EQ(MAX31865Error::GpioFailed, status.code);
        CHECK_EQ(static_cast<int32_t>(MAX31865Error::SpiTransferFailed),
                 status.detail);
        CHECK(strcmp("GPIO callback failed", status.msg) == 0);
        CHECK(ready);
        CHECK_EQ(1U, fixture.driver.health().gpioFailureCount);
    }
    return true;
}

bool nullCallbackMessagesReceiveStaticRoleFallbacks()
{
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        const FailureInjection failure{
            true,
            EventKind::LockBus,
            1U,
            {MAX31865Error::BusLockTimeout, nullptr, 17},
            FailureEffect::NotApplied,
            0U};
        CHECK(fixture.scripted.addFailure(failure));
        uint8_t output = 0xA5U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::BusLockTimeout, status.code);
        CHECK(status.msg != nullptr);
        CHECK(strcmp("bus lock callback failed", status.msg) == 0);
        CHECK_EQ(17, status.detail);
        CHECK(fixture.driver.lastOperationStatus().msg != nullptr);
        CHECK_EQ(0xA5U, output);
    }
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        const FailureInjection failure{
            true,
            EventKind::Transfer,
            1U,
            {MAX31865Error::SpiTransferFailed, nullptr, 18},
            FailureEffect::NotApplied,
            0U};
        CHECK(fixture.scripted.addFailure(failure));
        uint8_t output = 0xA5U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::SpiTransferFailed, status.code);
        CHECK(status.msg != nullptr);
        CHECK(strcmp("SPI transfer callback failed", status.msg) == 0);
        CHECK_EQ(18, status.detail);
        CHECK_EQ(0xA5U, output);
    }
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        const FailureInjection failure{
            true,
            EventKind::ChipSelectAssert,
            1U,
            {MAX31865Error::ChipSelectFailed, nullptr, 19},
            FailureEffect::NotApplied,
            0U};
        CHECK(fixture.scripted.addFailure(failure));
        uint8_t output = 0xA5U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::ChipSelectFailed, status.code);
        CHECK(status.msg != nullptr);
        CHECK(strcmp("chip-select callback failed", status.msg) == 0);
        CHECK_EQ(19, status.detail);
        CHECK_EQ(0xA5U, output);
    }
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.resetLog();
        const FailureInjection failure{
            true,
            EventKind::ReadDrdy,
            1U,
            {MAX31865Error::GpioFailed, nullptr, 20},
            FailureEffect::NotApplied,
            0U};
        CHECK(fixture.scripted.addFailure(failure));
        bool ready = true;
        const MAX31865Status status = fixture.driver.dataReady(ready);
        CHECK_EQ(MAX31865Error::GpioFailed, status.code);
        CHECK(status.msg != nullptr);
        CHECK(strcmp("GPIO callback failed", status.msg) == 0);
        CHECK_EQ(20, status.detail);
        CHECK(ready);
    }
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        const FailureInjection failure{
            true,
            EventKind::LockBus,
            1U,
            {MAX31865Error::InvalidState, nullptr, 21},
            FailureEffect::NotApplied,
            0U};
        CHECK(fixture.scripted.addFailure(failure));
        uint8_t output = 0xA5U;
        const MAX31865Status status =
            fixture.driver.readRegister(0U, output, 10U);
        CHECK_EQ(MAX31865Error::InvalidState, status.code);
        CHECK(status.msg != nullptr);
        CHECK(strcmp("bus lock callback failed", status.msg) == 0);
        CHECK_EQ(21, status.detail);
        CHECK_EQ(0U, fixture.driver.health().trackedFailureCount);
        CHECK_EQ(0xA5U, output);
    }
    return true;
}

bool callbackInvalidStateIsPreservedAndHealthNeutral()
{
    const EventKind roles[] = {
        EventKind::LockBus,
        EventKind::ChipSelectAssert,
        EventKind::Transfer};
    for (EventKind role : roles)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        const MAX31865Health before = fixture.driver.health();
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            role,
            1U,
            MAX31865Error::InvalidState)));
        uint8_t output = 0xA5U;
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.readRegister(0U, output, 10U).code);
        CHECK_EQ(0xA5U, output);
        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, after.state);
        CHECK(after.configurationKnown);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.busLockTimeoutCount, after.busLockTimeoutCount);
        CHECK_EQ(before.busLockFailureCount, after.busLockFailureCount);
        CHECK_EQ(before.spiTransferFailureCount,
                 after.spiTransferFailureCount);
        CHECK_EQ(before.chipSelectFailureCount, after.chipSelectFailureCount);
    }

    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    const MAX31865Health before = fixture.driver.health();
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ReadDrdy,
        1U,
        MAX31865Error::InvalidState)));
    bool ready = true;
    CHECK_EQ(MAX31865Error::InvalidState,
             fixture.driver.dataReady(ready).code);
    CHECK(ready);
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(MAX31865State::Converting, after.state);
    CHECK(after.configurationKnown);
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(before.gpioFailureCount, after.gpioFailureCount);
    return true;
}

bool actionFreeRecoverRejectionPreservesKnownReadyState()
{
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        const MAX31865Health before = fixture.driver.health();
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            MAX31865Error::InvalidState)));

        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.recover(100U).code);
        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, after.state);
        CHECK(after.configurationKnown);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.busLockTimeoutCount, after.busLockTimeoutCount);
        CHECK_EQ(before.busLockFailureCount, after.busLockFailureCount);
        CHECK_EQ(1U, fixture.scripted.eventCount());
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        const uint8_t expectedConfig =
            fixture.scripted.device().registerValue(
                max31865_cmd::REG_CONFIG);
        const MAX31865Health before = fixture.driver.health();
        fixture.scripted.resetLog();

        // recover() first synchronizes CS, then reads CONFIG while resolving
        // transient commands. Reject the following reset write without
        // transferring a byte; the verified baseline remains authoritative.
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer,
            2U,
            MAX31865Error::InvalidState)));
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.recover(100U).code);
        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, after.state);
        CHECK(after.configurationKnown);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.spiTransferFailureCount,
                 after.spiTransferFailureCount);
        CHECK_EQ(expectedConfig,
                 fixture.scripted.device().registerValue(
                     max31865_cmd::REG_CONFIG));
    }
    return true;
}

bool deassertInvalidStateIsATrackedFramingFailure()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::InvalidState)));
    uint8_t output = 0xA5U;
    const MAX31865Status status = fixture.driver.readRegister(
        max31865_cmd::REG_CONFIG, output, 20U);
    CHECK_EQ(MAX31865Error::ChipSelectFailed, status.code);
    CHECK_EQ(static_cast<int32_t>(MAX31865Error::InvalidState),
             status.detail);
    CHECK_EQ(0xA5U, output);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK(!health.configurationKnown);
    CHECK_EQ(1U, health.chipSelectFailureCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK(fixture.scripted.device().chipSelected());

    const uint32_t trackedBefore = health.trackedFailureCount;
    const uint8_t consecutiveBefore = health.consecutiveFailures;
    const uint32_t lastErrorBefore = health.lastErrorMs;
    bool ready = true;
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::ConfigurationUnknown,
             fixture.driver.stop(20U).code);
    CHECK_EQ(MAX31865Error::ConfigurationUnknown,
             fixture.driver.dataReady(ready).code);
    CHECK(ready);
    CHECK_EQ(MAX31865Error::ConfigurationUnknown,
             fixture.driver.readSample(sample).code);
    const MAX31865Health afterPreconditions = fixture.driver.health();
    CHECK_EQ(trackedBefore, afterPreconditions.trackedFailureCount);
    CHECK_EQ(consecutiveBefore, afterPreconditions.consecutiveFailures);
    CHECK_EQ(lastErrorBefore, afterPreconditions.lastErrorMs);
    return true;
}

bool primaryAndDeassertFailureComposeRestoreFailure()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        1U,
        MAX31865Error::SpiTransferFailed)));
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed)));
    uint8_t output = 0xA5U;
    const MAX31865Status status = fixture.driver.readRegister(
        max31865_cmd::REG_CONFIG,
        output,
        20U);
    CHECK_EQ(MAX31865Error::RestoreFailed, status.code);
    const int32_t expectedDetail = static_cast<int32_t>(
        (static_cast<uint32_t>(MAX31865Error::SpiTransferFailed) << 8U) |
        static_cast<uint32_t>(MAX31865Error::ChipSelectFailed));
    CHECK_EQ(expectedDetail, status.detail);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK_EQ(MAX31865DriverState::OFFLINE,
             fixture.driver.health().driverState);
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool firstLockTimeoutPreservesKnownReadyStateForMutatingOperations()
{
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            MAX31865Error::BusLockTimeout)));
        CHECK_EQ(
            MAX31865Error::BusLockTimeout,
            fixture.driver.setBias(true, 100U).code);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, health.state);
        CHECK(health.configurationKnown);
        CHECK_EQ(MAX31865DriverState::READY, health.driverState);
        CHECK_EQ(0U, health.consecutiveFailures);
        CHECK_EQ(1U, health.busLockTimeoutCount);
        CHECK_EQ(0U, health.trackedFailureCount);
        CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        MAX31865DeviceConfig desired = max31865DefaultDeviceConfig();
        desired.wireMode = MAX31865WireMode::ThreeWire;
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            MAX31865Error::BusLockTimeout)));
        CHECK_EQ(
            MAX31865Error::BusLockTimeout,
            fixture.driver.applyConfiguration(desired, 100U).code);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, health.state);
        CHECK(health.configurationKnown);
        CHECK_EQ(MAX31865DriverState::READY, health.driverState);
        CHECK_EQ(1U, health.busLockTimeoutCount);
        CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            MAX31865Error::BusLockTimeout)));
        CHECK_EQ(
            MAX31865Error::BusLockTimeout,
            fixture.driver.restoreWritableDefaults(100U).code);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, health.state);
        CHECK(health.configurationKnown);
        CHECK_EQ(MAX31865DriverState::READY, health.driverState);
        CHECK_EQ(1U, health.busLockTimeoutCount);
        CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus,
            1U,
            MAX31865Error::BusLockTimeout)));
        CHECK_EQ(
            MAX31865Error::BusLockTimeout,
            fixture.driver.recover(100U).code);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(MAX31865State::Ready, health.state);
        CHECK(health.configurationKnown);
        CHECK_EQ(MAX31865DriverState::READY, health.driverState);
        CHECK_EQ(1U, health.busLockTimeoutCount);
        CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }
    return true;
}

bool compositeOperationTimeoutStillIncrementsOriginCounter()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::Transfer,
        1U,
        10000U)));
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        1U,
        MAX31865Error::ChipSelectFailed)));
    uint8_t output = 0xA5U;
    const MAX31865Status status = fixture.driver.readRegister(
        max31865_cmd::REG_CONFIG,
        output,
        10U);
    CHECK_EQ(MAX31865Error::RestoreFailed, status.code);
    const int32_t expectedDetail = static_cast<int32_t>(
        (static_cast<uint32_t>(MAX31865Error::OperationTimeout) << 8U) |
        static_cast<uint32_t>(MAX31865Error::ChipSelectFailed));
    CHECK_EQ(expectedDetail, status.detail);
    CHECK_EQ(0xA5U, output);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(1U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK(!health.configurationKnown);
    return true;
}

bool zeroBudgetNestedCleanupDoesNotInventADeadline()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();

    // Continuous setup reaches its final CONFIG frame after fault clear,
    // VBIAS enable, and the stale-RTD flush. Fail that transfer, then make the
    // zero-budget idle restore spend a millisecond in its immediate CS callback
    // and fail its first deassert. Zero forbids callback-owned waiting but is
    // not a second elapsed-time deadline, so no timeout provenance is invented.
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        4U,
        MAX31865Error::SpiTransferFailed)));
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::ChipSelectAssert,
        5U,
        1000U)));
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        5U,
        MAX31865Error::ChipSelectFailed)));

    const MAX31865Status status = fixture.driver.startContinuous(100U);
    CHECK_EQ(MAX31865Error::RestoreFailed, status.code);
    const int32_t expectedDetail = static_cast<int32_t>(
        (static_cast<uint32_t>(MAX31865Error::SpiTransferFailed) << 8U) |
        static_cast<uint32_t>(MAX31865Error::ChipSelectFailed));
    CHECK_EQ(expectedDetail, status.detail);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(0U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK(!health.configurationKnown);
    CHECK(fixture.scripted.device().chipSelected());
    return true;
}

bool healthNeutralPrimaryRetainsCleanupTimeoutObservation()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        4U,
        MAX31865Error::InvalidState)));

    const MAX31865Health before = fixture.driver.health();
    const uint32_t clockBaseline = fixture.scripted.nowMsCallCount();
    // Three complete setup frames, the bias-settle boundary, the wired DRDY
    // proof, and the action-free fourth transfer consume 57 clock reads. Make
    // the following required-cleanup boundary expire the original operation.
    fixture.scripted.setNowMsAdvanceUsOnCall(
        clockBaseline + 58U,
        100000U);

    const MAX31865Status status = fixture.driver.startContinuous(100U);
    CHECK_EQ(MAX31865Error::InvalidState, status.code);
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
    CHECK_EQ(before.consecutiveFailures, after.consecutiveFailures);
    CHECK_EQ(before.lastErrorMs, after.lastErrorMs);
    CHECK_EQ(before.spiTransferFailureCount,
             after.spiTransferFailureCount);
    CHECK_EQ(before.operationTimeoutCount + 1U,
             after.operationTimeoutCount);
    CHECK_EQ(MAX31865State::Ready, after.state);
    CHECK(after.configurationKnown);
    CHECK_EQ(5U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK(!fixture.scripted.busLocked());
    CHECK(!fixture.scripted.device().chipSelected());
    return true;
}

bool zeroBudgetOneShotCleanupHasAFixedPassLimit()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();

    // Make the D5 transfer reach the device but fail at the callback boundary,
    // then consume the original operation budget. The driver must quarantine
    // the possibly-started one-shot with its internal no-wait cleanup context.
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer,
        4U,
        MAX31865Error::SpiTransferFailed,
        FailureEffect::Applied,
        10000000U)));

    // Each apparent D2 observation clears on verification and then reappears.
    // Advancing past every newly-created conversion horizon reproduces the
    // adversarial sequence that used to keep timeoutMs==0 cleanup looping.
    fixture.scripted.device().setAlternatingRegisterReadOverride(
        max31865_cmd::REG_FAULT_STATUS,
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE,
        0U);
    fixture.scripted.setNowMsAdvanceUs(100000U);

    const MAX31865Status status =
        fixture.driver.triggerSingleConversion(10000U);
    CHECK_EQ(MAX31865Error::RestoreFailed, status.code);
    // The original D5 frame failed and then crossed its deadline. The failure
    // stays first. The outer safety stop then composes it with exhaustion of
    // its own fixed no-wait pass budget.
    const int32_t expectedDetail = static_cast<int32_t>(
        (static_cast<uint32_t>(MAX31865Error::SpiTransferFailed) << 8U) |
        static_cast<uint32_t>(MAX31865Error::OperationTimeout));
    CHECK_EQ(expectedDetail, status.detail);

    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK(!health.configurationKnown);
    CHECK_EQ(1U, health.spiTransferFailureCount);
    CHECK_EQ(1U, health.operationTimeoutCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK(fixture.scripted.eventCount() < 100U);
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool readbackPatternLockTimeoutSkipsUnneededRestore()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::LockBus,
        2U,
        MAX31865Error::BusLockTimeout)));

    uint8_t observed = 0xA5U;
    CHECK_EQ(
        MAX31865Error::BusLockTimeout,
        fixture.driver.registerReadbackTest(observed, 100U).code);
    CHECK_EQ(0xA5U, observed);
    CHECK_EQ(1U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    CHECK_EQ(2U, fixture.scripted.matchingEventCount(EventKind::LockBus));
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Ready, health.state);
    CHECK(health.configurationKnown);
    CHECK_EQ(MAX31865DriverState::READY, health.driverState);
    CHECK_EQ(1U, health.busLockTimeoutCount);
    return true;
}

bool verifiedReadbackRestoreRecoversPriorCsFailureState()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    const uint8_t saved = fixture.scripted.device().registerValue(
        max31865_cmd::REG_LOW_FAULT_LSB);
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert,
        2U,
        MAX31865Error::ChipSelectFailed)));

    uint8_t observed = 0xA5U;
    const MAX31865Status status = fixture.driver.registerReadbackTest(
        observed,
        100U);
    CHECK_EQ(MAX31865Error::ChipSelectFailed, status.code);
    CHECK_EQ(0xA5U, observed);
    CHECK_EQ(saved,
             fixture.scripted.device().registerValue(
                 max31865_cmd::REG_LOW_FAULT_LSB));
    CHECK_EQ(5U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Ready, health.state);
    CHECK_EQ(MAX31865DriverState::DEGRADED, health.driverState);
    CHECK(health.configurationKnown);
    CHECK_EQ(1U, health.chipSelectFailureCount);
    CHECK_EQ(1U, health.trackedFailureCount);
    CHECK(!fixture.scripted.device().chipSelected());
    CHECK(!fixture.scripted.busLocked());
    return true;
}

bool moduloWraparoundDeadlinesRemainFinite()
{
    DriverFixture fixture;
    fixture.scripted.setTimeUs(
        (static_cast<uint64_t>(UINT32_MAX) - 1ULL) * 1000ULL);
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeTimedSuccess(
        EventKind::LockBus,
        1U,
        2000U)));
    uint8_t output = 0U;
    CHECK(fixture.driver.readRegister(
              max31865_cmd::REG_CONFIG,
              output,
              5U)
              .ok());
    const size_t transferIndex = firstEventOfKind(
        fixture.scripted,
        EventKind::Transfer);
    CHECK(transferIndex < fixture.scripted.eventCount());
    CHECK_EQ(3U, fixture.scripted.event(transferIndex).argument);
    return true;
}

bool beginAndRecoverResolvePreexistingTransientCommands()
{
    {
        DriverFixture fixture;
        CHECK(writeRawConfig(
            fixture.scripted,
            static_cast<uint8_t>(
                max31865_cmd::CONFIG_BIAS |
                max31865_cmd::CONFIG_FAULT_CYCLE_MANUAL_1)));
        fixture.scripted.advanceTimeUs(
            max31865_cmd::MANUAL_FAULT_STEP1_TO_OPEN_US);
        CHECK_EQ(
            max31865_cmd::CONFIG_FAULT_CYCLE_MANUAL_1,
            static_cast<uint8_t>(
                fixture.scripted.device().registerValue(
                    max31865_cmd::REG_CONFIG) &
                max31865_cmd::CONFIG_FAULT_CYCLE_MASK));
        CHECK(fixture.begin().ok());
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        CHECK_EQ(
            max31865_cmd::CONFIG_FAULT_CYCLE_NONE,
            static_cast<uint8_t>(
                fixture.scripted.device().registerValue(
                    max31865_cmd::REG_CONFIG) &
                max31865_cmd::CONFIG_FAULT_CYCLE_MASK));
    }

    {
        DriverFixture fixture;
        CHECK(fixture.scripted.device().enqueueSample(8000U));
        CHECK(writeRawConfig(
            fixture.scripted,
            static_cast<uint8_t>(
                max31865_cmd::CONFIG_BIAS |
                max31865_cmd::CONFIG_ONE_SHOT)));
        CHECK(fixture.scripted.device().oneShotActive());
        const uint64_t beginStartedUs = fixture.scripted.timeUs();
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.timeUs() - beginStartedUs >=
              static_cast<uint64_t>(
                  max31865_cmd::SINGLE_CONVERSION_60HZ_MS) * 1000ULL);
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        CHECK(!fixture.scripted.device().conversionRunning());
        CHECK(!fixture.scripted.device().dataReady());
    }

    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        CHECK(fixture.scripted.device().enqueueSample(8100U));
        CHECK(writeRawConfig(
            fixture.scripted,
            static_cast<uint8_t>(
                max31865_cmd::CONFIG_BIAS |
                max31865_cmd::CONFIG_ONE_SHOT)));
        CHECK(fixture.scripted.device().oneShotActive());
        const uint64_t recoverStartedUs = fixture.scripted.timeUs();
        CHECK(fixture.driver.recover(200U).ok());
        CHECK(fixture.scripted.timeUs() - recoverStartedUs >=
              static_cast<uint64_t>(
                  max31865_cmd::SINGLE_CONVERSION_60HZ_MS) * 1000ULL);
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        CHECK(!fixture.scripted.device().conversionRunning());
        CHECK(!fixture.scripted.device().dataReady());
    }
    return true;
}

bool recoverNeverRestoresFreshnessAfterDiscardedOneShot()
{
    DriverFixture fixture(false);
    CHECK(fixture.begin().ok());
    CHECK(fixture.scripted.device().enqueueSample(8200U));
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.advanceTimeMs(
        max31865_cmd::SINGLE_CONVERSION_60HZ_MS + 1U);
    fixture.scripted.resetLog();

    // recover(): synchronize is lock #1, elapsed FAULT_STATUS proof is #2,
    // RTD discard is #3, and the required idle CONFIG write is #4.
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::LockBus,
        4U,
        MAX31865Error::BusLockTimeout)));
    CHECK_EQ(MAX31865Error::BusLockTimeout,
             fixture.driver.recover(100U).code);
    const MAX31865Health health = fixture.driver.health();
    CHECK_EQ(MAX31865State::Fault, health.state);
    CHECK(!health.configurationKnown);
    CHECK(!fixture.scripted.device().dataReady());

    fixture.scripted.resetLog();
    MAX31865Sample output{};
    memset(&output, 0xA5, sizeof(output));
    const MAX31865Sample before = output;
    CHECK_EQ(MAX31865Error::ConfigurationUnknown,
             fixture.driver.poll(output).code);
    CHECK(memcmp(&output, &before, sizeof(output)) == 0);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    return true;
}

bool inheritedOneShotWaitUsesTheObservedNotch()
{
    // A1h is VBIAS on, one-shot running, 50 Hz notch: 66 ms (Rev 3 p.4).
    static constexpr uint8_t kRunning50Hz = 0xA1U;
    static constexpr uint8_t kRunning60Hz = 0xA0U;
    for (uint8_t mode = 0U; mode < 4U; ++mode)
    {
        const bool hasDrdy = (mode & 1U) != 0U;
        const bool throughRecover = (mode & 2U) != 0U;
        const auto resolve = [throughRecover](
                                 DriverFixture &fixture, uint32_t timeoutMs) {
            fixture.config.defaultOperationTimeoutMs = timeoutMs;
            return throughRecover
                ? fixture.driver.recover(timeoutMs)
                : fixture.begin();
        };

        // 60 ms are enough for the desired 60 Hz notch only.
        DriverFixture tooShort(hasDrdy);
        CHECK(!throughRecover || tooShort.begin().ok());
        CHECK(writeRawConfig(tooShort.scripted, kRunning50Hz));
        CHECK_EQ(MAX31865Error::OperationTimeout,
                 resolve(tooShort, 60U).code);
        CHECK_EQ(MAX31865State::Fault, tooShort.driver.state());
        CHECK(tooShort.driver.recover(200U).ok());
        CHECK(!tooShort.scripted.device().conversionRunning());

        DriverFixture enough(hasDrdy);
        CHECK(!throughRecover || enough.begin().ok());
        CHECK(writeRawConfig(enough.scripted, kRunning50Hz));
        CHECK(resolve(enough, 200U).ok());
        CHECK_EQ(MAX31865State::Ready, enough.driver.state());
        CHECK(!enough.scripted.device().conversionRunning());

        // The same notch keeps its own, shorter wait.
        DriverFixture same(hasDrdy);
        CHECK(!throughRecover || same.begin().ok());
        CHECK(writeRawConfig(same.scripted, kRunning60Hz));
        CHECK(resolve(same, 60U).ok());
        CHECK(!same.scripted.device().conversionRunning());

        // The wait after an ended voltage fault belongs to the same command.
        DriverFixture halted(hasDrdy);
        CHECK(!throughRecover || halted.begin().ok());
        CHECK(writeRawConfig(halted.scripted, kRunning50Hz));
        halted.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        halted.scripted.device().setFaultInputs(0U);
        const uint64_t startedUs = halted.scripted.timeUs();
        CHECK(resolve(halted, 250U).ok());
        CHECK(halted.scripted.timeUs() - startedUs >= 2U * 66000U);
    }

    // A failed recover() that changed nothing keeps the longer wait.
    DriverFixture kept(false);
    CHECK(writeRawConfig(kept.scripted, kRunning50Hz));
    kept.scripted.device().setFaultInputs(
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    CHECK_EQ(MAX31865Error::DeviceFault, kept.begin().code);
    kept.scripted.device().setFaultInputs(0U);
    kept.scripted.resetLog();
    // Locks: 1 chip select, 2 fault status, 3 fault clear, 4 fault recheck,
    // 5 fault status after the next full wait, 6 idle CONFIG.
    CHECK(kept.scripted.addFailure(makeFailure(
        EventKind::LockBus, 2U, MAX31865Error::BusLockTimeout)));
    CHECK_EQ(MAX31865Error::BusLockTimeout,
             kept.driver.recover(250U).code);
    const uint64_t startedUs = kept.scripted.timeUs();
    CHECK(kept.driver.recover(250U).ok());
    CHECK(kept.scripted.timeUs() - startedUs >= 66000U);
    CHECK(!kept.scripted.device().conversionRunning());

    // The same when only the last write of recover() was missing.
    DriverFixture unwritten(false);
    unwritten.config.defaultOperationTimeoutMs = 60U;
    CHECK(writeRawConfig(unwritten.scripted, kRunning50Hz));
    CHECK_EQ(MAX31865Error::OperationTimeout, unwritten.begin().code);
    unwritten.scripted.advanceTimeMs(20U);
    unwritten.scripted.resetLog();
    // Locks: 1 chip select, 2 fault status, 3 idle CONFIG.
    CHECK(unwritten.scripted.addFailure(makeFailure(
        EventKind::LockBus, 3U, MAX31865Error::BusLockTimeout)));
    CHECK_EQ(MAX31865Error::BusLockTimeout,
             unwritten.driver.recover(250U).code);
    unwritten.scripted.device().setFaultInputs(
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    unwritten.scripted.device().setFaultInputs(0U);
    const uint64_t haltedUs = unwritten.scripted.timeUs();
    CHECK(unwritten.driver.recover(250U).ok());
    CHECK(unwritten.scripted.timeUs() - haltedUs >= 66000U);
    return true;
}

bool settingsReadThatFindsOtherValuesEndsTrust()
{
    DriverFixture fixture;
    fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.setBias(true, 100U).ok());

    // A matching image changes nothing. Threshold LSB D0 is undefined.
    MAX31865Settings settings{};
    fixture.scripted.device().setRegisterReadOverride(
        max31865_cmd::REG_LOW_FAULT_LSB, 0xD1U);
    CHECK(fixture.driver.readConfiguration(settings, 100U).ok());
    CHECK_EQ(1000U, settings.deviceConfig.thresholds.lowCode);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.driver.health().configurationKnown);
    CHECK(fixture.driver.setBias(false, 100U).ok());

    // The chip restarts alone. CONFIG still matches, the thresholds do not.
    fixture.scripted.device().powerOnReset();
    const MAX31865Health before = fixture.driver.health();
    CHECK(fixture.driver.readConfiguration(settings, 100U).ok());
    CHECK_EQ(0U, settings.deviceConfig.thresholds.lowCode);
    CHECK_EQ(32767U, settings.deviceConfig.thresholds.highCode);
    const MAX31865Health after = fixture.driver.health();
    CHECK_EQ(before.trackedSuccessCount + 1U, after.trackedSuccessCount);
    CHECK(after.lastOperation.ok());
    CHECK_EQ(MAX31865State::Fault, after.state);
    CHECK(!after.configurationKnown);
    CHECK_EQ(MAX31865Error::InvalidState,
             fixture.driver.triggerSingleConversion(100U).code);
    CHECK_EQ(MAX31865Error::InvalidState,
             fixture.driver.startContinuous(100U).code);

    CHECK(fixture.driver.recover(200U).ok());
    CHECK(fixture.scripted.device().enqueueSample(9000U));
    MAX31865Sample sample{};
    CHECK_EQ(MAX31865Error::DeviceFault,
             fixture.driver.readOneShot(sample, 200U).code);
    CHECK_EQ(max31865_cmd::FAULT_HIGH_THRESHOLD, sample.faultStatus.raw);

    // One bit of any threshold byte is enough.
    for (uint8_t address = max31865_cmd::REG_HIGH_FAULT_MSB;
         address <= max31865_cmd::REG_LOW_FAULT_LSB; ++address)
    {
        CHECK(fixture.driver.recover(200U).ok());
        fixture.scripted.device().setRegisterReadOverride(
            address,
            static_cast<uint8_t>(
                fixture.scripted.device().registerValue(address) ^ 0x02U));
        CHECK(fixture.driver.readConfiguration(settings, 100U).ok());
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    CHECK(fixture.driver.recover(200U).ok());

    // One other CONFIG bit is enough as well.
    CHECK(writeRawConfig(fixture.scripted, max31865_cmd::CONFIG_FILTER_50HZ));
    CHECK(fixture.driver.readConfiguration(settings, 100U).ok());
    CHECK_EQ(MAX31865Filter::Hz50, settings.deviceConfig.filter);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    return true;
}

bool isPresenceWrite(const TransportEvent &event)
{
    return event.kind == EventKind::Transfer && event.length == 2U &&
        event.tx[0] == 0x86U && event.tx[1] == 0xAAU;
}

bool allZeroSettingsNeedAnAnsweringChip()
{
    MAX31865DeviceConfig zero = max31865DefaultDeviceConfig();
    zero.thresholds = {0U, 0U};

    // A good chip with these settings starts, and the pattern is gone.
    uint32_t framesUntilProof = 0U;
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        CHECK(fixture.begin().ok());
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        for (uint8_t address = 0x03U; address <= 0x06U; ++address)
        {
            CHECK_EQ(0U, fixture.scripted.device().registerValue(address));
        }
        for (size_t index = 0U; index < fixture.scripted.eventCount(); ++index)
        {
            const TransportEvent &event = fixture.scripted.event(index);
            if (isPresenceWrite(event))
            {
                CHECK_EQ(0U, framesUntilProof);
                // The readback is the next frame.
                framesUntilProof = event.matchingOrdinal + 1U;
            }
        }
        CHECK(framesUntilProof != 0U);
        CHECK(fixture.scripted.device().enqueueSample(4100U));
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::DeviceFault,
                 fixture.driver.readOneShot(sample, 200U).code);
        CHECK_EQ(max31865_cmd::FAULT_HIGH_THRESHOLD, sample.faultStatus.raw);
    }

    // A bus that reads only zeros, from any frame up to the proof on.
    for (uint32_t frames = 0U; frames < framesUntilProof; ++frames)
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        fixture.scripted.device().disconnectAfterFrames(frames);
        const MAX31865Status status = fixture.begin();
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed, status.code);
        CHECK_EQ(0x06AA00, status.detail);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK(!fixture.driver.health().configurationKnown);

        // recover() from Fault, first without and then with the chip.
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.recover(100U).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        fixture.scripted.device().reconnect();
        CHECK(fixture.driver.recover(100U).ok());
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());

        // The same from Ready, and for a setting call.
        fixture.scripted.device().disconnectAfterFrames(0U);
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.recover(100U).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
        CHECK(fixture.begin().ok());
        for (size_t index = 0U; index < fixture.scripted.eventCount(); ++index)
        {
            // Any other setting proves the chip by its own readback.
            CHECK(!isPresenceWrite(fixture.scripted.event(index)));
        }
        fixture.scripted.device().disconnectAfterFrames(0U);
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.applyConfiguration(zero, 100U).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        fixture.config.initialDeviceConfig.filter = MAX31865Filter::Hz50;
        CHECK(fixture.begin().ok());
        for (size_t index = 0U; index < fixture.scripted.eventCount(); ++index)
        {
            CHECK(!isPresenceWrite(fixture.scripted.event(index)));
        }
    }

    // A failed frame before, in or after the presence write keeps its code.
    for (uint32_t frame = framesUntilProof - 2U; frame <= framesUntilProof;
         ++frame)
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer, frame, MAX31865Error::SpiTransferFailed)));
        CHECK_EQ(MAX31865Error::SpiTransferFailed, fixture.begin().code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    {
        // The undefined D0 can read as one.
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        fixture.scripted.device().setRegisterReadOverride(
            max31865_cmd::REG_LOW_FAULT_LSB, 0xABU);
        CHECK(fixture.begin().ok());
    }

    // The bus is lost after recover() has seen the power-on image twice.
    {
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.device().powerOnReset();
        fixture.scripted.device().disconnectAfterFrames(4U);
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.recover(200U).code);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }

    // The communication test cannot restore what a zero bus never held. With
    // other settings, the verified restore proves the chip.
    for (const bool allZero : {true, false})
    {
        DriverFixture fixture;
        if (allZero)
        {
            fixture.config.initialDeviceConfig = zero;
        }
        CHECK(fixture.begin().ok());
        uint8_t readBack = 0U;
        CHECK(fixture.driver.registerReadbackTest(readBack, 100U).ok());
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
        if (allZero)
        {
            fixture.scripted.device().disconnectAfterFrames(0U);
        }
        else
        {
            // Only the pattern reads back wrong.
            fixture.scripted.device().setRegisterReadOverride(
                max31865_cmd::REG_LOW_FAULT_LSB, 0x02U, 2U);
        }
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 fixture.driver.registerReadbackTest(readBack, 100U).code);
        CHECK_EQ(allZero ? MAX31865State::Fault : MAX31865State::Ready,
                 fixture.driver.state());
        CHECK_EQ(!allZero, fixture.driver.health().configurationKnown);
        fixture.scripted.device().reconnect();
        CHECK(fixture.driver.recover(100U).ok());
    }
    {
        // A failed transfer says nothing about the chip.
        DriverFixture fixture;
        fixture.config.initialDeviceConfig = zero;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::Transfer, 2U, MAX31865Error::SpiTransferFailed)));
        uint8_t readBack = 0U;
        CHECK_EQ(MAX31865Error::SpiTransferFailed,
                 fixture.driver.registerReadbackTest(readBack, 100U).code);
        CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    }
    return true;
}

bool deadlineVectorsHoldInOneCall()
{
    // Group [deadline] of the driver rules, 32-bit clock. Vector 11 is not
    // decidable in 32 bits and stays out.
    struct Vector
    {
        const char *id;
        uint32_t startMs;
        uint32_t limitMs;
        size_t pollCount;
        uint32_t pollMs[6];
        bool expired[6];
    };
    static const Vector kVectors[] = {
        {"deadline-01", 1000U, 500U, 4U, {1000U, 1499U, 1500U, 1501U},
         {false, false, true, true}},
        {"deadline-02", 4294967096U, 500U, 6U,
         {4294967096U, 4294967295U, 0U, 299U, 300U, 5000U},
         {false, false, false, false, true, true}},
        {"deadline-03", 4294966796U, 500U, 3U, {4294967295U, 0U, 1U},
         {false, true, true}},
        {"deadline-04", 0U, 1U, 2U, {0U, 1U}, {false, true}},
        {"deadline-05", 7U, 100U, 2U, {106U, 107U}, {false, true}},
        {"deadline-06", 1000U, 500U, 1U, {2142721000U}, {true}},
        {"deadline-07", 1000U, 500U, 1U, {2151361000U}, {true}},
        {"deadline-08", 1000U, 500U, 1U, {2147485148U}, {true}},
        {"deadline-09", 1000U, 500U, 1U, {4294081000U}, {true}},
        {"deadline-10", 1000U, 500U, 1U, {4294908295U}, {true}},
        {"deadline-12", 1000U, 500U, 5U,
         {1500U, 2151361500U, 4294081500U, 1000U, 1499U},
         {true, true, true, true, true}},
        {"deadline-13", 4294962296U, 60000U, 2U, {4294963296U, 2151356000U},
         {false, true}},
        {"deadline-14", 1000U, 500U, 4U, {991U, 1000U, 1499U, 1500U},
         {false, false, false, true}},
        {"deadline-15", 5U, 20U, 4U, {4294967292U, 5U, 24U, 25U},
         {false, false, false, true}},
        {"deadline-16", 100000U, 500U, 3U, {40000U, 100499U, 100500U},
         {false, false, true}}};
    for (const Vector &vector : kVectors)
    {
        for (size_t last = 0U; last < vector.pollCount; ++last)
        {
            DriverFixture fixture;
            gClockReadings = ClockReadings{};
            fixture.config.transport.nowMs = listedNowMs;
            CHECK(fixture.begin().ok());
            uint32_t readings[7]{vector.startMs};
            memcpy(&readings[1], vector.pollMs, (last + 1U) * sizeof(uint32_t));
            gClockReadings = ClockReadings{readings, last + 2U, 0U};
            uint8_t value = 0xA5U;
            const MAX31865Status status = fixture.driver.readRegister(
                max31865_cmd::REG_CONFIG, value, vector.limitMs);
            const size_t used = gClockReadings.used;
            gClockReadings = ClockReadings{};
            const bool ended = status.code == MAX31865Error::OperationTimeout;
            if (ended != vector.expired[last] ||
                (!ended && (!status.ok() || used < last + 2U)))
            {
                fprintf(stderr, "%s, reading %zu\n", vector.id, last);
                return false;
            }
            CHECK_EQ(ended ? 0xA5U : max31865_cmd::CONFIG_RESET, value);
        }
    }
    return true;
}

bool noCallSleepsOrSendsMuchAfterItsDeadline()
{
    // The header promises at most 7 frames and no sleep after the limit.
    static constexpr uint32_t kLimitMs = 1000U;
    static constexpr uint32_t kMaxFrames = 7U;
    for (uint8_t call = 0U; call < 9U; ++call)
    {
        uint32_t worst = 0U;
        bool reached = true;
        for (uint32_t reading = 2U; reached; ++reading)
        {
            DriverFixture fixture((call & 1U) != 0U);
            fixture.config.defaultOperationTimeoutMs = kLimitMs;
            if (call != 0U)
            {
                CHECK(fixture.begin().ok());
            }
            if (call == 1U || call == 2U)
            {
                CHECK(fixture.driver.triggerSingleConversion(kLimitMs).ok());
            }
            fixture.scripted.resetLog();
            const uint32_t before = fixture.scripted.nowMsCallCount();
            const uint64_t startUs = fixture.scripted.timeUs();
            fixture.scripted.setNowMsAdvanceUsOnCall(
                before + reading, static_cast<uint64_t>(kLimitMs) * 1000U);
            MAX31865Sample sample{};
            MAX31865FaultStatus fault{};
            uint8_t readBack = 0U;
            switch (call)
            {
                case 0U: (void)fixture.begin(); break;
                case 1U: (void)fixture.driver.stop(kLimitMs); break;
                case 2U: (void)fixture.driver.recover(kLimitMs); break;
                case 3U:
                case 4U:
                    (void)fixture.driver.readOneShot(sample, kLimitMs);
                    break;
                case 5U: (void)fixture.driver.startContinuous(kLimitMs); break;
                case 6U:
                    (void)fixture.driver.runAutomaticFaultDetection(
                        fault, kLimitMs);
                    break;
                case 7U:
                    (void)fixture.driver.runManualFaultDetection(
                        fault, kLimitMs);
                    break;
                default:
                    (void)fixture.driver.registerReadbackTest(
                        readBack, kLimitMs);
                    break;
            }
            reached = fixture.scripted.nowMsCallCount() >= before + reading;
            uint32_t frames = 0U;
            for (size_t index = 0U; index < fixture.scripted.eventCount();
                 ++index)
            {
                const TransportEvent &event = fixture.scripted.event(index);
                if (event.timeUs < startUs + kLimitMs * 1000ULL)
                {
                    continue;
                }
                CHECK(event.kind != EventKind::SleepMs);
                frames += event.kind == EventKind::Transfer ? 1U : 0U;
            }
            worst = frames > worst ? frames : worst;
        }
        CHECK(worst <= kMaxFrames);
    }
    return true;
}

bool reportedChipRestartIsLocalAndNeedsRecovery()
{
    // Group [unknown_effect], id 06, and the refused calls around it.
    MAX31865 unbound;
    CHECK_EQ(MAX31865Error::NotInitialized,
             unbound.invalidateDeviceState().code);
    CHECK_EQ(MAX31865Error::NotInitialized,
             unbound.lastOperationStatus().code);

    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.startContinuous(100U).ok());
        fixture.scripted.advanceTimeMs(60U);
        fixture.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        MAX31865FaultStatus fault{};
        CHECK_EQ(MAX31865Error::DeviceFault,
                 fixture.driver.readFaultStatus(fault, 100U).code);
        fixture.scripted.device().setFaultInputs(0U);

        fixture.scripted.device().powerOnReset();
        fixture.scripted.resetLog();
        const uint32_t clockReads = fixture.scripted.nowMsCallCount();
        const MAX31865Health before = fixture.driver.health();
        CHECK(before.hasLastFaultStatus);
        CHECK(fixture.driver.invalidateDeviceState().ok());
        CHECK_EQ(0U, fixture.scripted.eventCount());
        CHECK_EQ(clockReads, fixture.scripted.nowMsCallCount());
        const MAX31865Health after = fixture.driver.health();
        CHECK_EQ(MAX31865State::Fault, after.state);
        CHECK(!after.configurationKnown);
        CHECK(!after.hasLastFaultStatus);
        CHECK_EQ(0U, after.lastFaultStatus);
        CHECK(after.lastOperation.ok());
        CHECK_EQ(before.trackedSuccessCount, after.trackedSuccessCount);
        CHECK_EQ(before.trackedFailureCount, after.trackedFailureCount);
        CHECK_EQ(before.consecutiveFailures, after.consecutiveFailures);

        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::ConfigurationUnknown,
                 fixture.driver.poll(sample).code);
        CHECK_EQ(MAX31865Error::ConfigurationUnknown,
                 fixture.driver.readSample(sample).code);
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.startContinuous(100U).code);
        CHECK_EQ(0U, fixture.scripted.eventCount());

        // Continuous mode leaves nothing to wait for.
        const uint64_t startUs = fixture.scripted.timeUs();
        CHECK(fixture.driver.recover(100U).ok());
        CHECK(fixture.scripted.timeUs() - startUs < 1000U);
        MAX31865FaultThresholds thresholds{};
        CHECK(fixture.driver.readFaultThresholdsRaw(thresholds, 100U).ok());
        CHECK_EQ(1000U, thresholds.lowCode);
        CHECK_EQ(8500U, thresholds.highCode);
        CHECK(fixture.scripted.device().enqueueSample(8192U));
        CHECK(fixture.driver.readOneShot(sample, 200U).ok());
        CHECK_EQ(1U, sample.sampleCounter);
    }
    return true;
}

bool reportedChipRestartKeepsTheOneShotWait()
{
    // Group [not_before], id 04: the chip may not have restarted at all.
    for (const bool hasDrdy : {false, true})
    {
        DriverFixture fixture(hasDrdy);
        fixture.config.initialDeviceConfig.filter = MAX31865Filter::Hz50;
        CHECK(fixture.begin().ok());
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        const uint64_t armedUs = fixture.scripted.timeUs();
        fixture.scripted.advanceTimeMs(10U);
        CHECK(fixture.driver.invalidateDeviceState().ok());
        fixture.scripted.resetLog();
        CHECK_EQ(MAX31865Error::OperationTimeout,
                 fixture.driver.recover(40U).code);
        CHECK_EQ(0U, fixture.scripted.matchingEventCount(EventKind::Transfer));
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK(fixture.driver.recover(100U).ok());
        CHECK(fixture.scripted.timeUs() - armedUs >= 67000U);
        CHECK(!fixture.scripted.device().conversionRunning());
        CHECK(!hasDrdy || !fixture.scripted.device().dataReady());

        // The result was ready but unread. It is dropped, not given out.
        CHECK(fixture.scripted.device().enqueueSample(8192U));
        CHECK(fixture.driver.triggerSingleConversion(100U).ok());
        fixture.scripted.advanceTimeMs(70U);
        fixture.driver.tick(
            static_cast<uint32_t>(fixture.scripted.timeUs() / 1000U));
        CHECK(fixture.driver.invalidateDeviceState().ok());
        CHECK(fixture.driver.recover(100U).ok());
        MAX31865Sample sample{};
        CHECK_EQ(MAX31865Error::NoData, fixture.driver.poll(sample).code);
        CHECK_EQ(0U, fixture.driver.health().sampleFrameSuccessCount);
    }
    return true;
}

MAX31865Status highPin(void *, MAX31865Pin, bool *level)
{
    *level = true;
    return MAX31865Status::Ok();
}

bool reportedChipRestartReplacesTheRebind()
{
    // A restart during a one-shot with wired DRDY: the fault clear of stop()
    // removes the power-on image. recover() then waits until the result is
    // overdue, and invalidateDeviceState() makes this wait shorter.
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    fixture.scripted.device().powerOnReset();
    fixture.scripted.device().setFaultInputs(
        max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
    fixture.scripted.advanceTimeMs(60U);
    CHECK_EQ(MAX31865Error::DeviceFault, fixture.driver.stop(100U).code);
    fixture.scripted.device().setFaultInputs(0U);
    CHECK(!fixture.driver.recover(100U).ok());
    CHECK(fixture.driver.invalidateDeviceState().ok());
    CHECK(fixture.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());

    // A broken DRDY line: the result is there, but the pin stays high.
    DriverFixture broken;
    broken.config.transport.readPin = highPin;
    CHECK(broken.begin().ok());
    CHECK(broken.driver.triggerSingleConversion(100U).ok());
    broken.scripted.advanceTimeMs(60U);
    CHECK(!broken.driver.recover(50U).ok());
    broken.scripted.resetLog();
    CHECK(broken.driver.invalidateDeviceState().ok());
    CHECK(broken.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, broken.driver.state());
    return true;
}

bool limitsOfDocumentedValuesAreExact()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    // Threshold codes 0 to 32767, low not above high.
    CHECK(fixture.driver.setFaultThresholdsRaw({0U, 0U}, 100U).ok());
    CHECK(fixture.driver.setFaultThresholdsRaw({1U, 32766U}, 100U).ok());
    CHECK(fixture.driver.setFaultThresholdsRaw({32767U, 32767U}, 100U).ok());
    CHECK_EQ(MAX31865Error::InvalidArgument,
             fixture.driver.setFaultThresholdsRaw({0U, 32768U}, 100U).code);
    CHECK_EQ(MAX31865Error::InvalidArgument,
             fixture.driver.setFaultThresholdsRaw({2U, 1U}, 100U).code);
    // Connection and notch: every documented value and its neighbours.
    for (uint8_t raw = 0U; raw < 6U; ++raw)
    {
        fixture.scripted.resetLog(); // It holds 1024 events.
        const bool wire = raw >= 2U && raw <= 4U;
        CHECK_EQ(wire, fixture.driver.setWireMode(
            static_cast<MAX31865WireMode>(raw), 100U).ok());
        CHECK_EQ(raw <= 1U, fixture.driver.setFilter(
            static_cast<MAX31865Filter>(raw), 100U).ok());
    }
    CHECK(fixture.driver.setBias(true, 100U).ok());
    CHECK_EQ(max31865_cmd::CONFIG_BIAS,
             fixture.scripted.device().registerValue(max31865_cmd::REG_CONFIG) &
                 max31865_cmd::CONFIG_BIAS);
    CHECK(fixture.driver.setBias(false, 100U).ok());
    // Registers 00h to 07h.
    uint8_t value = 0U;
    uint8_t all[9]{};
    CHECK(fixture.driver.readRegister(0x07U, value, 100U).ok());
    CHECK(!fixture.driver.readRegister(0x08U, value, 100U).ok());
    CHECK(fixture.driver.readRegisters(0x00U, all, 8U, 100U).ok());
    CHECK(!fixture.driver.readRegisters(0x00U, all, 9U, 100U).ok());
    CHECK(!fixture.driver.readRegisters(0x01U, all, 8U, 100U).ok());
    // Time limits up to 2^31 - 1 ms.
    CHECK(fixture.driver.readRegister(0x00U, value, 2147483647U).ok());
    CHECK_EQ(MAX31865Error::InvalidArgument,
             fixture.driver.readRegister(0x00U, value, 2147483648U).code);
    // Reference resistor 350 ohm to 10 kohm.
    MAX31865RtdConfig rtd = fixture.driver.rtdConfig();
    rtd.maximumTemperatureC = 0.0F;
    for (const float ohms : {350.0F, 350.1F, 9999.0F, 10000.0F})
    {
        rtd.referenceResistorOhms = ohms;
        CHECK(fixture.driver.setRtdConfig(rtd).ok());
    }
    for (const float ohms : {349.9F, 10000.1F})
    {
        rtd.referenceResistorOhms = ohms;
        CHECK_EQ(MAX31865Error::InvalidArgument,
                 fixture.driver.setRtdConfig(rtd).code);
    }
    // Automatic fault detection up to 100 us input filter.
    rtd.referenceResistorOhms = 400.0F;
    MAX31865FaultStatus fault{};
    for (const uint32_t rcUs : {0U, 1U, 99U, 100U, 101U})
    {
        fixture.scripted.resetLog();
        rtd.inputFilterTimeConstantUs = rcUs;
        CHECK(fixture.driver.setRtdConfig(rtd).ok());
        CHECK_EQ(rcUs <= 100U,
                 fixture.driver.runAutomaticFaultDetection(fault, 100U).ok());
        CHECK(fixture.driver.runManualFaultDetection(fault, 100U).ok());
    }
    // Clock steps of 1 to 1000 ms. 0 is the old default and counts as 1.
    for (const uint32_t stepMs : {0U, 1U, 999U, 1000U, 1001U})
    {
        DriverFixture stepped;
        stepped.config.clockResolutionMs = stepMs;
        const MAX31865Status status = stepped.begin();
        CHECK_EQ(stepMs <= 1000U ? MAX31865Error::Ok
                                 : MAX31865Error::InvalidArgument,
                 status.code);
        CHECK_EQ(stepMs <= 1000U ? 0 : 1001, status.detail);
        CHECK_EQ(stepMs <= 1000U, stepped.scripted.eventCount() != 0U);
    }
    // The first invalid field is the one that is reported.
    DriverFixture invalid;
    invalid.config.offlineThreshold = 0U;
    invalid.config.clockResolutionMs = 1001U;
    CHECK_EQ(0, invalid.begin().detail);
    return true;
}

bool lostChipNeverLooksLikeAMeasurement()
{
    // The idle line reads all zeros or all ones.
    for (const uint8_t idle : {uint8_t{0x00U}, uint8_t{0xFFU}})
    {
        DriverFixture absent;
        absent.scripted.device().disconnectAfterFrames(0U, idle);
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed, absent.begin().code);
        CHECK_EQ(MAX31865State::Fault, absent.driver.state());
        CHECK_EQ(MAX31865Error::RegisterVerifyFailed,
                 absent.driver.recover(100U).code);

        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.device().disconnectAfterFrames(0U, idle);
        MAX31865Sample sample{};
        CHECK(!fixture.driver.readSample(sample).ok());
        CHECK((sample.flags & MAX31865_SAMPLE_FLAG_DATA_VALID) == 0U);
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        fixture.scripted.device().reconnect();
        CHECK(fixture.driver.recover(100U).ok());
        fixture.scripted.device().disconnectAfterFrames(0U, idle);
        MAX31865FaultStatus fault{};
        // Zeros are a valid "no fault". The header says so.
        CHECK_EQ(idle == 0U, fixture.driver.readFaultStatus(fault, 100U).ok());
        if (idle != 0U)
        {
            CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
            fixture.scripted.device().reconnect();
            CHECK(fixture.driver.recover(100U).ok());
            fixture.scripted.device().disconnectAfterFrames(0U, idle);
        }
        float ohms = 0.0F;
        float moreOhms = 0.0F;
        float lowC = 0.0F;
        float highC = 0.0F;
        MAX31865FaultThresholds thresholds{};
        // The values are returned, but the trust ends with the first call.
        CHECK(fixture.driver.readFaultThresholdsRaw(thresholds, 100U).ok());
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.readFaultThresholdsResistance(
                     ohms, moreOhms, 100U).code);
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.readFaultThresholdsTemperature(
                     lowC, highC, 100U).code);
        MAX31865DeviceInfo info{};
        DriverFixture probed;
        CHECK(probed.begin().ok());
        probed.scripted.device().disconnectAfterFrames(0U, idle);
        CHECK_EQ(MAX31865Error::ProbeMismatch, probed.driver.probe(info).code);
        CHECK(!fixture.driver.setBias(true, 100U).ok());
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    }
    return true;
}

bool callsListedAsReadOnlySendNoWrite()
{
    // Rows without "setting" in the effect table of MAX31865.h.
    for (const bool continuous : {false, true})
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        if (continuous)
        {
            CHECK(fixture.driver.startContinuous(100U).ok());
        }
        fixture.scripted.advanceTimeMs(60U);
        fixture.scripted.resetLog();
        MAX31865Sample sample{};
        MAX31865DeviceInfo info{};
        MAX31865Settings settings{};
        MAX31865FaultStatus fault{};
        MAX31865FaultThresholds thresholds{};
        MAX31865RegisterDump dump[8]{};
        size_t count = 0U;
        bool ready = false;
        uint8_t bytes[2]{};
        float low = 0.0F;
        float high = 0.0F;
        CHECK(fixture.driver.dataReady(ready, 100U).ok());
        // Code 0 of the model is a low-threshold fault. The result is not
        // the point here.
        (void)fixture.driver.readSample(sample, 100U);
        (void)fixture.driver.readFaultStatus(fault, 100U);
        CHECK_EQ(!continuous, fixture.driver.probe(info).ok());
        CHECK_EQ(!continuous,
                 fixture.driver.readConfiguration(settings, 100U).ok());
        CHECK_EQ(!continuous, fixture.driver.readFaultThresholdsRaw(
            thresholds, 100U).ok());
        CHECK_EQ(!continuous, fixture.driver.readFaultThresholdsResistance(
            low, high, 100U).ok());
        (void)fixture.driver.readFaultThresholdsTemperature(low, high, 100U);
        CHECK_EQ(!continuous,
                 fixture.driver.readRegister(1U, bytes[0], 100U).ok());
        CHECK_EQ(!continuous,
                 fixture.driver.readRegisters(1U, bytes, 2U, 100U).ok());
        CHECK_EQ(!continuous, fixture.driver.dumpRegisters(
            dump, 8U, count, 100U).ok());
        CHECK(fixture.scripted.matchingEventCount(EventKind::Transfer) != 0U);
        CHECK_EQ(0U, writeFrameCount(fixture.scripted));

        fixture.scripted.resetLog();
        CHECK(fixture.driver.setOfflineThreshold(4U).ok());
        CHECK_EQ(!continuous, fixture.driver.setRtdConfig(
            fixture.driver.rtdConfig()).ok());
        CHECK(fixture.driver.invalidateDeviceState().ok());
        CHECK_EQ(0U, fixture.scripted.eventCount());
    }
    return true;
}

// Sends the first bytes of one matching frame to the chip, then fails.
struct PartialTransfer
{
    uint8_t address;
    size_t payloadBytes;
    uint32_t frames;
};
PartialTransfer gPartialTransfer{};

MAX31865Status partialTransfer(
    void *user,
    const uint8_t *tx,
    uint8_t *rx,
    size_t length,
    uint32_t timeoutMs)
{
    auto &scripted = *static_cast<ScriptedMax31865Transport *>(user);
    if (tx[0] != gPartialTransfer.address)
    {
        return scripted.transfer(tx, rx, length, timeoutMs);
    }
    ++gPartialTransfer.frames;
    if (gPartialTransfer.payloadBytes == 0U || gPartialTransfer.frames > 1U)
    {
        return scripted.transfer(tx, rx, length, timeoutMs);
    }
    (void)scripted.transfer(
        tx, rx, gPartialTransfer.payloadBytes + 1U, timeoutMs);
    return MAX31865Status::Error(
        MAX31865Error::SpiTransferFailed, "frame stopped early");
}

bool stoppedThresholdWriteIsUnknownUntilRecovery()
{
    // The chip takes each byte of the four-byte write on its own.
    static const uint8_t kAfterBytes[3][4] = {
        {0x8AU, 0xFEU, 0x00U, 0x00U},
        {0x8AU, 0xCEU, 0x00U, 0x00U},
        {0x8AU, 0xCEU, 0x24U, 0x00U}};
    const uint8_t before[4] = {0xFFU, 0xFEU, 0x00U, 0x00U};
    for (size_t bytes = 1U; bytes <= 3U; ++bytes)
    {
        DriverFixture fixture;
        gPartialTransfer = PartialTransfer{
            max31865_cmd::WRITE_BIT | max31865_cmd::REG_HIGH_FAULT_MSB, 0U, 0U};
        fixture.config.transport.transfer = partialTransfer;
        CHECK(fixture.begin().ok());
        const auto chipHolds = [&fixture](const uint8_t expected[4]) {
            for (uint8_t index = 0U; index < 4U; ++index)
            {
                const uint8_t address = static_cast<uint8_t>(
                    max31865_cmd::REG_HIGH_FAULT_MSB + index);
                if (fixture.scripted.device().registerValue(address) !=
                    expected[index])
                {
                    return false;
                }
            }
            return true;
        };
        CHECK(chipHolds(before));

        gPartialTransfer.payloadBytes = bytes;
        gPartialTransfer.frames = 0U;
        CHECK_EQ(MAX31865Error::SpiTransferFailed,
                 fixture.driver.setFaultThresholdsRaw(
                     {0x1234U, 0x4567U}, 100U).code);
        CHECK_EQ(1U, gPartialTransfer.frames); // Never repeated by itself.
        CHECK(chipHolds(kAfterBytes[bytes - 1U]));
        CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
        CHECK(!fixture.driver.health().configurationKnown);
        fixture.scripted.resetLog();
        CHECK_EQ(MAX31865Error::InvalidState,
                 fixture.driver.startContinuous(100U).code);
        CHECK_EQ(0U, fixture.scripted.eventCount());

        // The refused setting was never accepted, so the old one comes back.
        CHECK(fixture.driver.recover(100U).ok());
        CHECK(chipHolds(before));
        CHECK(fixture.driver.setFaultThresholdsRaw(
            {0x1234U, 0x4567U}, 100U).ok());
        const uint8_t wanted[4] = {0x8AU, 0xCEU, 0x24U, 0x68U};
        CHECK(chipHolds(wanted));
    }
    return true;
}

bool sameObservableState(const MAX31865Health &a, const MAX31865Health &b)
{
    return a.state == b.state && a.driverState == b.driverState &&
        a.lastOperation.code == b.lastOperation.code &&
        a.configurationKnown == b.configurationKnown &&
        a.hasLastFaultStatus == b.hasLastFaultStatus &&
        a.lastFaultStatus == b.lastFaultStatus &&
        a.offlineThreshold == b.offlineThreshold &&
        a.consecutiveFailures == b.consecutiveFailures &&
        a.trackedSuccessCount == b.trackedSuccessCount &&
        a.trackedFailureCount == b.trackedFailureCount &&
        a.sampleFrameSuccessCount == b.sampleFrameSuccessCount &&
        a.sampleFrameFailureCount == b.sampleFrameFailureCount &&
        a.spiTransferFailureCount == b.spiTransferFailureCount &&
        a.faultObservationCount == b.faultObservationCount &&
        a.lastSampleTimestampUs == b.lastSampleTimestampUs;
}

bool twoDriversDoNotInfluenceEachOther()
{
    for (const bool swapped : {false, true})
    {
        // Begin order, notch, thresholds, DRDY and limits differ.
        DriverFixture first(!swapped);
        DriverFixture second(swapped);
        first.config.initialDeviceConfig.filter = MAX31865Filter::Hz50;
        first.config.initialDeviceConfig.thresholds = {1000U, 20000U};
        first.config.offlineThreshold = 2U;
        second.config.initialDeviceConfig.thresholds = {2000U, 30000U};
        second.config.initialDeviceConfig.wireMode =
            MAX31865WireMode::ThreeWire;
        CHECK(first.begin().ok());
        CHECK(second.begin().ok());
        DriverFixture &bad = swapped ? second : first;
        DriverFixture &good = swapped ? first : second;
        const uint8_t goodConfig = swapped
            ? max31865_cmd::CONFIG_FILTER_50HZ
            : max31865_cmd::CONFIG_3WIRE;
        const uint16_t goodLow = swapped ? 1000U : 2000U;
        const uint16_t badLow = swapped ? 2000U : 1000U;

        CHECK(good.driver.startContinuous(100U).ok());
        CHECK(bad.driver.triggerSingleConversion(100U).ok());
        CHECK_EQ(MAX31865State::Converting, good.driver.state());

        // Setting, fault bits, failures and samples of one object.
        MAX31865Health untouched = good.driver.health();
        good.scripted.resetLog();
        CHECK(bad.driver.stop(100U).ok());
        CHECK(bad.driver.setBias(true, 100U).ok());
        CHECK(bad.driver.setOfflineThreshold(3U).ok());
        bad.scripted.device().setFaultInputs(
            max31865_cmd::FAULT_OVER_UNDER_VOLTAGE);
        MAX31865FaultStatus fault{};
        CHECK_EQ(MAX31865Error::DeviceFault,
                 bad.driver.readFaultStatus(fault, 100U).code);
        bad.scripted.device().setFaultInputs(0U);
        CHECK(bad.driver.clearFaults(100U).ok());
        for (uint32_t frame = 0U; frame < 3U; ++frame)
        {
            bad.scripted.resetLog();
            bad.scripted.clearFailures();
            CHECK(bad.scripted.addFailure(makeFailure(
                EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
            uint8_t value = 0U;
            CHECK(!bad.driver.readRegister(0U, value, 100U).ok());
        }
        CHECK_EQ(MAX31865DriverState::OFFLINE, bad.driver.health().driverState);
        bad.scripted.resetLog();
        CHECK(bad.scripted.addFailure(makeFailure(
            EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
        CHECK(!bad.driver.setBias(false, 100U).ok());
        CHECK_EQ(MAX31865State::Fault, bad.driver.state());
        CHECK(sameObservableState(untouched, good.driver.health()));
        CHECK_EQ(0U, good.scripted.eventCount());

        // The other object still delivers samples of its own chip.
        CHECK(good.scripted.device().enqueueSample(9000U));
        CHECK(good.scripted.device().enqueueSample(9001U));
        MAX31865Sample sample{};
        good.scripted.advanceTimeMs(70U);
        CHECK(good.driver.poll(sample).ok());
        CHECK_EQ(1U, sample.sampleCounter);
        CHECK_EQ(MAX31865DriverState::READY, good.driver.health().driverState);

        // Recovery of one, then of the other: each writes its own settings.
        untouched = good.driver.health();
        good.scripted.resetLog();
        CHECK(bad.driver.recover(100U).ok());
        CHECK(sameObservableState(untouched, good.driver.health()));
        CHECK_EQ(0U, good.scripted.eventCount());
        const MAX31865Health recovered = bad.driver.health();
        bad.scripted.resetLog();
        good.scripted.device().powerOnReset();
        CHECK(good.driver.invalidateDeviceState().ok());
        CHECK(good.driver.recover(100U).ok());
        CHECK(sameObservableState(recovered, bad.driver.health()));
        CHECK_EQ(0U, bad.scripted.eventCount());
        MAX31865FaultThresholds thresholds{};
        CHECK(good.driver.readFaultThresholdsRaw(thresholds, 100U).ok());
        CHECK_EQ(goodLow, thresholds.lowCode);
        CHECK(bad.driver.readFaultThresholdsRaw(thresholds, 100U).ok());
        CHECK_EQ(badLow, thresholds.lowCode);
        CHECK_EQ(goodConfig, good.scripted.device().registerValue(
            max31865_cmd::REG_CONFIG));
        good.driver.end();
        CHECK_EQ(MAX31865State::Ready, bad.driver.state());
    }
    return true;
}

bool jobEndVectorsKeepTheFirstResult()
{
    // Group [job_end], ids 01 to 07. Both codes of a failed cleanup stand in
    // the detail of RestoreFailed, a later timeout in operationTimeoutCount.
    struct Vector
    {
        const char *id;
        bool transferFails;
        bool limitPasses;
        bool cleanupFails;
        MAX31865Error code;
        int32_t detail;
    };
    const auto both = [](MAX31865Error first, MAX31865Error later) {
        return static_cast<int32_t>(first) * 256 + static_cast<int32_t>(later);
    };
    const Vector vectors[] = {
        {"job_end-01", false, true, false, MAX31865Error::OperationTimeout, 0},
        {"job_end-02", false, true, true, MAX31865Error::RestoreFailed,
         both(MAX31865Error::OperationTimeout,
              MAX31865Error::ChipSelectFailed)},
        {"job_end-03", true, true, false, MAX31865Error::SpiTransferFailed, 0},
        {"job_end-05", true, true, true, MAX31865Error::RestoreFailed,
         both(MAX31865Error::SpiTransferFailed,
              MAX31865Error::ChipSelectFailed)},
        {"job_end-04", true, false, true, MAX31865Error::RestoreFailed,
         both(MAX31865Error::SpiTransferFailed,
              MAX31865Error::ChipSelectFailed)},
        {"job_end-06", false, false, false, MAX31865Error::Ok, 0},
        {"job_end-07", false, false, true, MAX31865Error::ChipSelectFailed, 0}};
    for (const Vector &vector : vectors)
    {
        DriverFixture fixture;
        CHECK(fixture.begin().ok());
        fixture.scripted.resetLog();
        const uint64_t elapsedUs = vector.limitPasses ? 10000U : 0U;
        if (vector.transferFails)
        {
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed,
                FailureEffect::NotApplied, elapsedUs)));
        }
        else
        {
            CHECK(fixture.scripted.addFailure(makeTimedSuccess(
                EventKind::Transfer, 1U, elapsedUs)));
        }
        if (vector.cleanupFails)
        {
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::ChipSelectDeassert, 1U,
                MAX31865Error::ChipSelectFailed)));
        }
        uint8_t value = 0U;
        const MAX31865Status status = fixture.driver.readRegister(
            max31865_cmd::REG_CONFIG, value, 10U);
        if (status.code != vector.code || status.detail != vector.detail)
        {
            fprintf(stderr, "%s: %s, detail %ld\n", vector.id,
                    max31865ErrorName(status.code),
                    static_cast<long>(status.detail));
            return false;
        }
        CHECK_EQ(vector.limitPasses ? 1U : 0U,
                 fixture.driver.health().operationTimeoutCount);
        // The limit passes after the end of the call: nothing changes.
        fixture.scripted.advanceTimeMs(1000U);
        CHECK_EQ(vector.code, fixture.driver.lastOperationStatus().code);
        CHECK_EQ(1U, fixture.scripted.matchingEventCount(EventKind::Transfer));
    }
    return true;
}

bool unknownEffectVectorsHoldForSettings()
{
    // Group [unknown_effect], ids 05, 07 and 08. This driver proves the state
    // again only with recover(), which goes back to the last good setting A.
    static constexpr uint16_t kLowA = 1000U;
    static constexpr uint16_t kLowB = 2000U;
    for (uint8_t vector = 0U; vector < 3U; ++vector)
    {
        const bool nothingSent = vector == 0U;
        const bool late = vector == 2U;
        for (uint32_t frame = 1U; frame <= 4U; ++frame)
        {
            DriverFixture fixture;
            fixture.config.initialDeviceConfig.thresholds = {kLowA, 30000U};
            CHECK(fixture.begin().ok());
            fixture.scripted.resetLog();
            if (nothingSent && frame > 1U)
            {
                break; // Later frames follow a write that was sent.
            }
            CHECK(fixture.scripted.addFailure(
                late ? makeTimedSuccess(EventKind::Transfer, frame, 100000U)
                     : makeFailure(
                           EventKind::Transfer, frame,
                           nothingSent ? MAX31865Error::InvalidState
                                       : MAX31865Error::SpiTransferFailed,
                           nothingSent ? FailureEffect::NotApplied
                                       : FailureEffect::Applied)));
            const MAX31865Status status = fixture.driver.setFaultThresholdsRaw(
                {kLowB, 30000U}, 100U);
            CHECK_EQ(nothingSent ? MAX31865Error::InvalidState
                     : late      ? MAX31865Error::OperationTimeout
                                 : MAX31865Error::SpiTransferFailed,
                     status.code);
            CHECK_EQ(nothingSent, fixture.driver.health().configurationKnown);
            CHECK_EQ(frame,
                     fixture.scripted.matchingEventCount(EventKind::Transfer));

            fixture.scripted.resetLog();
            fixture.scripted.clearFailures();
            MAX31865Sample sample{};
            CHECK(fixture.scripted.device().enqueueSample(8192U));
            if (!nothingSent)
            {
                CHECK_EQ(MAX31865Error::InvalidState,
                         fixture.driver.readOneShot(sample, 200U).code);
                CHECK_EQ(MAX31865Error::ConfigurationUnknown,
                         fixture.driver.poll(sample).code);
                CHECK_EQ(0U, fixture.scripted.eventCount());
                CHECK(fixture.driver.recover(100U).ok());
            }
            CHECK(fixture.driver.readOneShot(sample, 200U).ok());
            MAX31865FaultThresholds thresholds{};
            CHECK(fixture.driver.readFaultThresholdsRaw(
                thresholds, 100U).ok());
            CHECK_EQ(kLowA, thresholds.lowCode);
        }
    }
    return true;
}

bool rawReadsWorkInFaultAndJudgeNothing()
{
    MAX31865RegisterDump dump[8]{};
    size_t count = 0U;
    uint8_t bytes[8]{};
    uint8_t value = 0U;
    MAX31865 unbound;
    CHECK_EQ(MAX31865Error::NotInitialized,
             unbound.readRegister(0U, value, 100U).code);

    DriverFixture fixture;
    fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
    CHECK(fixture.begin().ok());
    // Other values in Ready: the raw read does not end the trust.
    fixture.scripted.device().powerOnReset();
    CHECK(fixture.driver.readRegisters(3U, bytes, 4U, 100U).ok());
    CHECK_EQ(0xFFU, bytes[0]);
    CHECK(fixture.driver.dumpRegisters(dump, 8U, count, 100U).ok());
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    CHECK(fixture.driver.health().configurationKnown);

    // Busy during a conversion.
    CHECK(fixture.driver.startContinuous(100U).ok());
    fixture.scripted.resetLog();
    CHECK_EQ(MAX31865Error::Busy,
             fixture.driver.readRegister(0U, value, 100U).code);
    CHECK_EQ(MAX31865Error::Busy,
             fixture.driver.readRegisters(3U, bytes, 4U, 100U).code);
    CHECK_EQ(MAX31865Error::Busy,
             fixture.driver.dumpRegisters(dump, 8U, count, 100U).code);
    CHECK_EQ(0U, fixture.scripted.eventCount());
    CHECK(fixture.driver.stop(100U).ok());

    CHECK(fixture.driver.invalidateDeviceState().ok());
    fixture.scripted.resetLog();
    count = 0U;
    CHECK(fixture.driver.dumpRegisters(dump, 8U, count, 100U).ok());
    CHECK_EQ(8U, count);
    CHECK(fixture.driver.readRegisters(0U, bytes, 8U, 100U).ok());
    for (uint8_t address = 0U; address < 8U; ++address)
    {
        const uint8_t live = fixture.scripted.device().registerValue(address);
        CHECK(fixture.driver.readRegister(address, value, 100U).ok());
        CHECK_EQ(live, value);
        CHECK_EQ(live, bytes[address]);
        CHECK_EQ(live, dump[address].value);
    }
    CHECK_EQ(0U, writeFrameCount(fixture.scripted));
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());
    CHECK(!fixture.driver.health().configurationKnown);

    // Every write stays closed.
    fixture.scripted.resetLog();
    const MAX31865DeviceConfig config = fixture.config.initialDeviceConfig;
    MAX31865FaultStatus fault{};
    MAX31865Sample sample{};
    const MAX31865Status refused[] = {
        fixture.driver.applyConfiguration(config, 100U),
        fixture.driver.configureMeasurement(
            MAX31865WireMode::FourWire, MAX31865Filter::Hz60, 100U),
        fixture.driver.setBias(true, 100U),
        fixture.driver.setWireMode(MAX31865WireMode::ThreeWire, 100U),
        fixture.driver.setFilter(MAX31865Filter::Hz50, 100U),
        fixture.driver.setFaultThresholdsRaw({0U, 1U}, 100U),
        fixture.driver.setFaultThresholdsResistance(1.0F, 2.0F, 100U),
        fixture.driver.setFaultThresholdsTemperature(1.0F, 2.0F, 100U),
        fixture.driver.writeRegister(3U, 0x12U, 100U),
        fixture.driver.writeRegisterVerified(3U, 0x12U, value, 100U),
        fixture.driver.restoreWritableDefaults(100U),
        fixture.driver.registerReadbackTest(value, 100U),
        fixture.driver.startContinuous(100U),
        fixture.driver.triggerSingleConversion(100U),
        fixture.driver.readOneShot(sample, 100U),
        fixture.driver.stop(100U),
        fixture.driver.clearFaults(100U),
        fixture.driver.runAutomaticFaultDetection(fault, 100U),
        fixture.driver.runManualFaultDetection(fault, 100U)};
    for (const MAX31865Status &status : refused)
    {
        CHECK(status.code == MAX31865Error::InvalidState ||
              status.code == MAX31865Error::ConfigurationUnknown);
    }
    CHECK_EQ(0U, fixture.scripted.eventCount());

    // A failed read leaves the output alone. An uncertain chip select is made
    // high before the next frame, or the chip would take it as more data.
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert, 2U, MAX31865Error::ChipSelectFailed)));
    value = 0x5AU;
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.readRegister(3U, value, 100U).code);
    CHECK_EQ(MAX31865Error::ChipSelectFailed,
             fixture.driver.readRegister(3U, value, 100U).code);
    CHECK_EQ(0x5AU, value);
    fixture.scripted.resetLog();
    fixture.scripted.clearFailures();
    CHECK(fixture.driver.readRegister(3U, value, 100U).ok());
    CHECK_EQ(EventKind::ChipSelectDeassert, fixture.scripted.event(1U).kind);
    CHECK_EQ(MAX31865State::Fault, fixture.driver.state());

    // The end of an armed one-shot is still waited for.
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(fixture.driver.triggerSingleConversion(100U).ok());
    const uint64_t armedUs = fixture.scripted.timeUs();
    CHECK(fixture.driver.invalidateDeviceState().ok());
    CHECK(fixture.driver.readRegisters(0U, bytes, 8U, 100U).ok());
    fixture.scripted.resetLog();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(fixture.scripted.timeUs() - armedUs >= 55000U);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());

    // A raw read of the result makes a wired DRDY high again. recover() then
    // waits until nothing can run, and not longer.
    DriverFixture wired(true);
    CHECK(wired.begin().ok());
    CHECK(wired.driver.triggerSingleConversion(100U).ok());
    const uint64_t startUs = wired.scripted.timeUs();
    wired.scripted.resetLog();
    CHECK(wired.scripted.addFailure(makeFailure(
        EventKind::ChipSelectDeassert, 1U, MAX31865Error::ChipSelectFailed)));
    fault = {};
    CHECK(!wired.driver.readFaultStatus(fault, 100U).ok());
    CHECK_EQ(MAX31865State::Fault, wired.driver.state());
    wired.scripted.advanceTimeMs(60U);
    bool level = true;
    CHECK(wired.scripted.device().readDrdy(level).ok());
    CHECK(!level);
    CHECK(wired.driver.dumpRegisters(dump, 8U, count, 100U).ok());
    CHECK(wired.scripted.device().readDrdy(level).ok());
    CHECK(level);
    CHECK(wired.driver.recover(100U).ok());
    CHECK_EQ(MAX31865State::Ready, wired.driver.state());
    CHECK(wired.scripted.timeUs() - startUs <= 115000U);
    return true;
}

bool sameSettings(const MAX31865DeviceConfig &a, const MAX31865DeviceConfig &b)
{
    return a.wireMode == b.wireMode && a.filter == b.filter &&
        a.biasEnabled == b.biasEnabled &&
        a.thresholds.lowCode == b.thresholds.lowCode &&
        a.thresholds.highCode == b.thresholds.highCode;
}

bool desiredConfigurationIsReadableInEveryState()
{
    const MAX31865DeviceConfig first{
        MAX31865WireMode::ThreeWire, MAX31865Filter::Hz50, true,
        {1000U, 8500U}};
    DriverFixture fixture;
    const MAX31865 &driver = fixture.driver;
    CHECK(sameSettings(max31865DefaultDeviceConfig(),
                       driver.desiredConfiguration()));
    fixture.config.initialDeviceConfig = first;
    fixture.scripted.device().disconnectAfterFrames(0U);
    CHECK(!fixture.begin().ok());
    CHECK_EQ(MAX31865State::Fault, driver.state());
    CHECK(sameSettings(first, driver.desiredConfiguration()));
    fixture.scripted.device().reconnect();
    CHECK(fixture.driver.recover(100U).ok());

    // A setting that failed is not wanted, one that worked is.
    MAX31865DeviceConfig second = first;
    second.filter = MAX31865Filter::Hz60;
    second.biasEnabled = false;
    fixture.scripted.device().disconnectAfterFrames(0U);
    CHECK(!fixture.driver.applyConfiguration(second, 100U).ok());
    CHECK_EQ(MAX31865State::Fault, driver.state());
    CHECK(sameSettings(first, driver.desiredConfiguration()));
    fixture.scripted.device().reconnect();
    CHECK(fixture.driver.recover(100U).ok());
    CHECK(fixture.driver.applyConfiguration(second, 100U).ok());
    CHECK(fixture.driver.startContinuous(100U).ok());
    fixture.scripted.resetLog();
    CHECK(sameSettings(second, driver.desiredConfiguration()));
    CHECK_EQ(0U, fixture.scripted.eventCount());
    fixture.driver.end();
    CHECK(sameSettings(max31865DefaultDeviceConfig(),
                       driver.desiredConfiguration()));
    return true;
}

bool desiredConfigurationIsWhatTheChipHoldsInReady()
{
    // Both calls send more frames after the settings are proven. An error of a
    // late frame then leaves the new settings, in the chip and in the driver.
    for (const bool defaults : {false, true})
    {
        bool failedWithNewSettings = false;
        for (uint32_t frame = 1U;; ++frame)
        {
            CHECK(frame < 20U);
            DriverFixture fixture;
            fixture.config.initialDeviceConfig.thresholds = {1000U, 8500U};
            CHECK(fixture.begin().ok());
            fixture.scripted.resetLog();
            CHECK(fixture.scripted.addFailure(makeFailure(
                EventKind::LockBus, frame, MAX31865Error::BusLockTimeout)));
            uint8_t readBack = 0U;
            const MAX31865Status status = defaults
                ? fixture.driver.restoreWritableDefaults(100U)
                : fixture.driver.writeRegisterVerified(
                      max31865_cmd::REG_HIGH_FAULT_MSB, 0x60U, readBack, 100U);
            if (fixture.driver.state() == MAX31865State::Ready)
            {
                const uint16_t high =
                    fixture.driver.desiredConfiguration().thresholds.highCode;
                CHECK_EQ(fixture.scripted.device().registerValue(
                             max31865_cmd::REG_HIGH_FAULT_MSB),
                         high >> 7U);
                failedWithNewSettings =
                    failedWithNewSettings || (!status.ok() && high != 8500U);
            }
            if (status.ok())
            {
                break;
            }
        }
        CHECK(failedWithNewSettings);
    }
    return true;
}

bool rawReadsAndProbeCountNoFault()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.device().forceReadySample(
        1000U, max31865_cmd::FAULT_LOW_THRESHOLD);
    uint8_t value = 0U;
    uint8_t bytes[8]{};
    MAX31865RegisterDump dump[8]{};
    size_t count = 0U;
    MAX31865DeviceInfo info{};
    CHECK(fixture.driver.readRegister(7U, value, 100U).ok());
    CHECK_EQ(max31865_cmd::FAULT_LOW_THRESHOLD, value);
    CHECK(fixture.driver.readRegisters(0U, bytes, 8U, 100U).ok());
    CHECK(fixture.driver.dumpRegisters(dump, 8U, count, 100U).ok());
    CHECK(fixture.driver.probe(info).ok());
    CHECK_EQ(max31865_cmd::FAULT_LOW_THRESHOLD, info.rawFaultStatus);
    CHECK_EQ(0U, fixture.driver.health().faultObservationCount);
    CHECK(!fixture.driver.health().hasLastFaultStatus);
    return true;
}

bool healthVectorsCountFailuresInARow()
{
    // Group [health], ids 01 and 02.
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    uint8_t value = 0U;
    const auto fail = [&fixture, &value](bool late) {
        fixture.scripted.resetLog();
        fixture.scripted.clearFailures();
        (void)fixture.scripted.addFailure(
            late ? makeTimedSuccess(EventKind::Transfer, 1U, 100000U)
                 : makeFailure(EventKind::Transfer, 1U,
                               MAX31865Error::SpiTransferFailed));
        const MAX31865Status status =
            fixture.driver.readRegister(0U, value, 100U);
        // OFFLINE is a label. The call was not refused.
        return !status.ok() &&
            fixture.scripted.matchingEventCount(EventKind::Transfer) == 1U;
    };
    const auto shows = [&fixture](uint8_t failures, bool offline) {
        const MAX31865Health health = fixture.driver.health();
        return health.consecutiveFailures == failures &&
            (health.driverState == MAX31865DriverState::OFFLINE) == offline;
    };
    for (uint8_t round = 0U; round < 2U; ++round)
    {
        for (uint8_t count = 1U; count <= 4U; ++count)
        {
            CHECK(fail(false));
            CHECK(shows(count, false));
        }
        if (round == 0U)
        {
            fixture.scripted.clearFailures();
            CHECK(fixture.driver.readRegister(0U, value, 100U).ok());
            CHECK(shows(0U, false));
        }
    }
    // Refused by the library, by the adapter, and a failed probe.
    CHECK(!fixture.driver.readRegister(0U, value, 0x80000000U).ok());
    CHECK(shows(4U, false));
    fixture.scripted.resetLog();
    fixture.scripted.clearFailures();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer, 1U, MAX31865Error::InvalidState)));
    CHECK(!fixture.driver.readRegister(0U, value, 100U).ok());
    CHECK(shows(4U, false));
    fixture.scripted.resetLog();
    fixture.scripted.clearFailures();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
    MAX31865DeviceInfo info{};
    CHECK(!fixture.driver.probe(info).ok());
    CHECK(shows(4U, false));
    // No bus lock, so nothing reached the chip.
    for (const MAX31865Error code :
         {MAX31865Error::BusLockTimeout, MAX31865Error::BusLockFailed})
    {
        fixture.scripted.resetLog();
        fixture.scripted.clearFailures();
        CHECK(fixture.scripted.addFailure(makeFailure(
            EventKind::LockBus, 1U, code)));
        CHECK_EQ(code, fixture.driver.readRegister(0U, value, 100U).code);
        CHECK(shows(4U, false));
    }
    CHECK_EQ(1U, fixture.driver.health().busLockTimeoutCount);
    CHECK_EQ(1U, fixture.driver.health().busLockFailureCount);
    CHECK(fail(true)); // A timeout counts like a failed transfer.
    CHECK(shows(5U, true));
    fixture.scripted.clearFailures();
    CHECK(fixture.driver.readRegister(0U, value, 100U).ok());
    CHECK(shows(0U, false));
    return true;
}

bool thresholdReadsEndTheTrustInAResetChip()
{
    struct Change
    {
        uint8_t address; // 0 is a reset of the chip.
        uint8_t value;
        bool trusted;
        uint16_t lowCode;
        uint16_t highCode;
    };
    // 8500 is 42h 68h and 7000 is 36h B0h. D0 is not defined.
    const Change changes[] = {
        {4U, 0x68U, true, 7000U, 8500U},  {4U, 0x69U, true, 7000U, 8500U},
        {6U, 0xB1U, true, 7000U, 8500U},  {4U, 0x6AU, false, 7000U, 8501U},
        {6U, 0xB2U, false, 7001U, 8500U}, {0U, 0U, false, 0U, 0x7FFFU}};
    for (uint8_t kind = 0U; kind < 3U; ++kind)
    {
        for (const Change &change : changes)
        {
            DriverFixture fixture;
            fixture.config.initialDeviceConfig.thresholds = {7000U, 8500U};
            CHECK(fixture.begin().ok());
            const bool reset = change.address == 0U;
            if (reset)
            {
                fixture.scripted.device().powerOnReset();
            }
            else
            {
                fixture.scripted.device().setRegisterReadOverride(
                    change.address, change.value, 1U);
            }
            fixture.scripted.resetLog();
            MAX31865FaultThresholds raw{1U, 2U};
            float low = -1.0F;
            float high = -1.0F;
            const MAX31865Status status =
                kind == 0U ? fixture.driver.readFaultThresholdsRaw(raw, 100U)
                : kind == 1U
                ? fixture.driver.readFaultThresholdsResistance(
                      low, high, 100U)
                : fixture.driver.readFaultThresholdsTemperature(
                      low, high, 100U);
            CHECK_EQ(change.trusted ? MAX31865State::Ready
                                    : MAX31865State::Fault,
                     fixture.driver.state());
            CHECK_EQ(change.trusted,
                     fixture.driver.health().configurationKnown);
            CHECK_EQ(1U, fixture.scripted.matchingEventCount(
                             EventKind::Transfer));
            CHECK_EQ(0U, writeFrameCount(fixture.scripted));
            // The power-on codes have no temperature.
            CHECK_EQ(kind != 2U || !reset, status.ok());
            if (kind == 0U)
            {
                CHECK_EQ(change.lowCode, raw.lowCode);
                CHECK_EQ(change.highCode, raw.highCode);
            }
            else if (status.ok())
            {
                CHECK(high > low);
                CHECK(low > (kind == 1U && !reset ? 85.0F : -40.0F));
            }
            CHECK_EQ(change.trusted,
                     fixture.driver.startContinuous(100U).ok());
            CHECK(fixture.driver.recover(100U).ok());
            CHECK_EQ(0x42U, fixture.scripted.device().registerValue(3U));
        }
    }

    // A failed read says nothing about the settings.
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    fixture.scripted.resetLog();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
    MAX31865FaultThresholds raw{};
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.readFaultThresholdsRaw(raw, 100U).code);
    CHECK_EQ(MAX31865State::Ready, fixture.driver.state());
    return true;
}

bool sensorFaultClearsTheFailuresInARow()
{
    DriverFixture fixture;
    CHECK(fixture.begin().ok());
    uint8_t value = 0U;
    MAX31865FaultStatus fault{};
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
    fixture.scripted.resetLog();
    CHECK(!fixture.driver.readRegister(0U, value, 100U).ok());
    CHECK_EQ(1U, fixture.driver.health().consecutiveFailures);
    const MAX31865Health before = fixture.driver.health();

    fixture.scripted.device().forceReadySample(
        1000U, max31865_cmd::FAULT_LOW_THRESHOLD);
    fixture.scripted.setTimeUs(300000ULL);
    for (uint8_t count = 1U; count <= 10U; ++count)
    {
        CHECK_EQ(MAX31865Error::DeviceFault,
                 fixture.driver.readFaultStatus(fault, 100U).code);
        const MAX31865Health health = fixture.driver.health();
        CHECK_EQ(0U, health.consecutiveFailures);
        CHECK_EQ(MAX31865DriverState::READY, health.driverState);
        CHECK(health.online);
        CHECK_EQ(before.trackedFailureCount, health.trackedFailureCount);
        CHECK_EQ(before.trackedSuccessCount + count,
                 health.trackedSuccessCount);
        CHECK_EQ(count, health.faultObservationCount);
    }
    CHECK(fixture.driver.health().lastOkMs >= 300U);

    // A failed transfer in the fault read still counts.
    fixture.scripted.resetLog();
    fixture.scripted.clearFailures();
    CHECK(fixture.scripted.addFailure(makeFailure(
        EventKind::Transfer, 1U, MAX31865Error::SpiTransferFailed)));
    CHECK_EQ(MAX31865Error::SpiTransferFailed,
             fixture.driver.readFaultStatus(fault, 100U).code);
    CHECK_EQ(1U, fixture.driver.health().consecutiveFailures);
    return true;
}

} // namespace

int main()
{
    const TestCase tests[] = {
        {"constructor/end zero I/O", constructorAndEndAreZeroIoAndFullyResetState},
        {"invalid begin is callback-free", invalidBeginConfigurationsPerformNoCallbacks},
        {"public preconditions are callback-free",
         publicPreconditionsAreCallbackFreeAndPreserveOutputs},
        {"power-ready failure has no protocol operation",
         powerReadyFailureDoesNotCreateAProtocolOperation},
        {"health timestamps use operation start",
         healthTimestampsUseTheCapturedOperationStart},
        {"begin applies full image", successfulBeginAppliesAndVerifiesCompleteImage},
        {"unused DRDY callback", unusedDrdyCallbackIsAcceptedWhenCapabilityIsFalse},
        {"cached no-conversion readiness is callback-free",
         cachedNoConversionReadinessIsCallbackFree},
        {"nonadvancing sleep", nonadvancingSleepFailsFinitelyAndRestoresIdleState},
        {"late millisecond sleep is skipped",
         finalDeadlineCheckPreventsLateMillisecondSleep},
        {"late sub-millisecond delay is skipped",
         finalDeadlineCheckPreventsLateSubmillisecondDelay},
        {"typed transactional configuration",
         runtimeConfigurationIsTypedTransactionalAndStateGuarded},
        {"recover after failed begin", failedBeginRetainsBindingForExplicitRecovery},
        {"health failure streak", failureStreakTransitionsDegradedOfflineAndBackToReady},
        {"probe health-neutral status", probeIsHealthNeutralAndPreservesLastOperation},
        {"probe CS failure preserves accounting",
         failedProbeLosesCsAuthorityWithoutTrackingTheFailure},
        {"canonical transaction transcript",
         oneTransactionHasCanonicalCsLockAndDelayOrdering},
        {"remaining deadline", remainingDeadlineIsPassedToCallbacks},
        {"lock deadline cleanup", deadlineExpiryAfterLockAlwaysUnlocksWithoutSelecting},
        {"transfer deadline classification",
         deadlineExpiryAfterTransferReportsTimeoutNotCleanupFailure},
        {"zero-timeout immediate frame",
         zeroTimeoutAllowsOneClockAdvancingImmediateFrame},
        {"zero-timeout readSingle checks once",
         zeroTimeoutReadSingleChecksOnceWithoutSleeping},
        {"expired operation performs no bus callback",
         expiredOperationInvokesNoNewBusCallback},
        {"post-assert deadline cutoff",
         deadlineExpiryAfterCsAssertionSkipsSetupAndTransferButCleansUp},
        {"cleanup phase deadline matrix",
         cleanupPhaseDeadlineMatrixIsBoundedAndTransactional},
        {"cleanup timeout keeps the earlier error",
         cleanupTimeoutKeepsTheEarlierErrorAndCounts},
        {"cleanup failure timeout provenance",
         cleanupFailureRetainsEarlierDeadlineObservation},
        {"timed lock failure stays the result",
         timedLockFailuresStayTheResultAndCountTheTimeout},
        {"timed synchronization lock failure",
         timedSynchronizationLockFailureStaysTheResult},
        {"timed synchronization lock success deasserts uncertain CS",
         timedSynchronizationLockSuccessStillDeassertsUncertainChipSelect},
        {"timed synchronization deassert failure retains safety status",
         timedSynchronizationDeassertFailureRetainsSafetyStatus},
        {"timed safety cleanup provenance",
         timedSafetyCleanupFailureRetainsDeadlineProvenance},
        {"applied CS assertion failure cleanup",
         failedAppliedCsAssertionIsDeassertedBeforeUnlock},
        {"CS assertion InvalidState remains action-free",
         actionFreeCsAssertInvalidStateDoesNotCreateHiddenUncertainty},
        {"baseline CS deassert InvalidState is untracked",
         baselineCsDeassertInvalidStateRemainsAnUntrackedPrecondition},
        {"uncertain CS deassert InvalidState is framing failure",
         uncertainCsDeassertInvalidStateIsATrackedFramingFailure},
        {"callback status normalization", callbackErrorsAreNormalizedByTransportRole},
        {"null callback message fallbacks",
         nullCallbackMessagesReceiveStaticRoleFallbacks},
        {"callback InvalidState is health-neutral",
         callbackInvalidStateIsPreservedAndHealthNeutral},
        {"action-free recover rejection preserves Ready",
         actionFreeRecoverRejectionPreservesKnownReadyState},
        {"deassert InvalidState is tracked framing failure",
         deassertInvalidStateIsATrackedFramingFailure},
        {"combined primary/cleanup failure",
         primaryAndDeassertFailureComposeRestoreFailure},
        {"first lock timeout preserves known Ready mutation state",
         firstLockTimeoutPreservesKnownReadyStateForMutatingOperations},
        {"composite timeout increments originating counter",
         compositeOperationTimeoutStillIncrementsOriginCounter},
        {"zero-budget nested cleanup has no elapsed deadline",
         zeroBudgetNestedCleanupDoesNotInventADeadline},
        {"health-neutral primary retains cleanup timeout provenance",
         healthNeutralPrimaryRetainsCleanupTimeoutObservation},
        {"zero-budget one-shot cleanup has a fixed pass limit",
         zeroBudgetOneShotCleanupHasAFixedPassLimit},
        {"readback pre-write lock timeout preserves Ready",
         readbackPatternLockTimeoutSkipsUnneededRestore},
        {"verified readback restore recovers CS-failure lifecycle",
         verifiedReadbackRestoreRecoversPriorCsFailureState},
        {"deadline wraparound", moduloWraparoundDeadlinesRemainFinite},
        {"begin/recover resolve transient command state",
         beginAndRecoverResolvePreexistingTransientCommands},
        {"recover never restores discarded one-shot freshness",
         recoverNeverRestoresFreshnessAfterDiscardedOneShot},
        {"inherited one-shot waits for the observed notch",
         inheritedOneShotWaitUsesTheObservedNotch},
        {"settings read that finds other values ends trust",
         settingsReadThatFindsOtherValuesEndsTrust},
        {"all-zero settings need an answering chip",
         allZeroSettingsNeedAnAnsweringChip},
        {"deadline vectors", deadlineVectorsHoldInOneCall},
        {"work after the deadline is bounded",
         noCallSleepsOrSendsMuchAfterItsDeadline},
        {"reported chip restart", reportedChipRestartIsLocalAndNeedsRecovery},
        {"reported chip restart keeps the one-shot wait",
         reportedChipRestartKeepsTheOneShotWait},
        {"reported chip restart replaces the rebind",
         reportedChipRestartReplacesTheRebind},
        {"exact limits of documented values", limitsOfDocumentedValuesAreExact},
        {"lost chip never looks like a measurement",
         lostChipNeverLooksLikeAMeasurement},
        {"read-only calls send no write", callsListedAsReadOnlySendNoWrite},
        {"stopped threshold write is unknown until recovery",
         stoppedThresholdWriteIsUnknownUntilRecovery},
        {"two drivers", twoDriversDoNotInfluenceEachOther},
        {"job end vectors", jobEndVectorsKeepTheFirstResult},
        {"unknown effect vectors", unknownEffectVectorsHoldForSettings},
        {"raw reads work in Fault", rawReadsWorkInFaultAndJudgeNothing},
        {"desired configuration is readable in every state",
         desiredConfigurationIsReadableInEveryState},
        {"desired configuration is what the chip holds in Ready",
         desiredConfigurationIsWhatTheChipHoldsInReady},
        {"raw reads and probe count no fault", rawReadsAndProbeCountNoFault},
        {"health vectors", healthVectorsCountFailuresInARow},
        {"a sensor fault clears the failures in a row",
         sensorFaultClearsTheFailuresInARow},
        {"threshold reads end the trust in a reset chip",
         thresholdReadsEndTheTrustInAResetChip}};
    return runTests(tests, sizeof(tests) / sizeof(tests[0]));
}
