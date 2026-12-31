/**
 * @file MAX31865.h
 * @brief Framework-neutral managed synchronous MAX31865 driver API.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "MAX31865/CommandTable.h"
#include "MAX31865/Config.h"
#include "MAX31865/Protocol.h"
#include "MAX31865/Status.h"
#include "MAX31865/Transport.h"
#include "MAX31865/Version.h"

/** @cond INTERNAL
 * Unsupported private implementation declarations. They are forward-declared
 * here only because the class stores no public definition for them.
 */
struct MAX31865BusSession;
struct MAX31865OperationContext;
enum class MAX31865TrackingOutcome : uint8_t;
/** @endcond */

/**
 * @brief Deterministic, application-scheduled synchronous MAX31865 driver.
 *
 * The class owns chip-level protocol and desired/observed state while borrowing
 * every transport resource. It performs no hidden retry, recovery, task
 * scheduling, logging, allocation, or application policy. Public methods are
 * not ISR-safe or internally thread-safe; applications serialize each complete
 * driver call and use one transport arbiter shared by every SPI-bus client.
 * Lifecycle, argument, and timeout validation completes before a protocol
 * operation is created; a rejected precondition invokes no transport callback
 * and is not a tracked health failure.
 *
 * ### Longest time of a call
 * Every call that talks to the chip blocks. It ends at the first clock reading
 * with `now - start >= timeoutMs`. After that it never sleeps. It only finishes
 * the callback that is running and sends at most 7 more short frames, to leave
 * the chip in a known state. So a call can pass its limit by the longest time
 * of one callback, for example a transfer that waits for the framework. If the
 * transfer succeeded but was too late, the result is OperationTimeout. begin()
 * adds `powerReadyDelayMs`.
 *
 * If more than one step fails, the call returns the first error. A limit that
 * passes after it only counts in `operationTimeoutCount`. If the cleanup fails
 * too, the result is RestoreFailed with the first code in bits 15:8 of `detail`
 * and the cleanup code in bits 7:0.
 *
 * The clock has 32 bits. The time from the start to the next clock reading
 * must stay within 4294905295 ms (49.7 days). A reading up to 60 s older than
 * the start counts as no progress. A clock set back by more than that ends a
 * limit or a conversion wait too early and can add millions to `overrunCount`.
 *
 * ### What each call does to the chip
 * A setting is gone after a power cycle. The chip has no memory, no wear and no
 * permanent function, and it switches no load. VBIAS heats the sensor a little.
 *
 * | Calls | Effect | Limits | Undo |
 * | --- | --- | --- | --- |
 * | begin(), recover() | setting (all), clears faults, ends a conversion | waits for a running one-shot | applyConfiguration() |
 * | applyConfiguration(), configureMeasurement(), setBias(), setWireMode(), setFilter() | setting | only in Ready | set the old value |
 * | setFaultThresholdsRaw(), setFaultThresholdsResistance(), setFaultThresholdsTemperature() | setting | codes 0 to 32767, low not above high | set the old value |
 * | writeRegister(), writeRegisterVerified() | setting | CONFIG without D6, D5 and D3:D1, thresholds | set the old value |
 * | restoreWritableDefaults() | setting (all), clears faults | only in Ready | applyConfiguration() |
 * | startContinuous(), triggerSingleConversion(), readOneShot() | setting (VBIAS, conversion), clears faults and the old result | settling time first | stop() |
 * | stop(), poll(), readSingle() | setting (idle VBIAS after a one-shot), clears the result, stop() also clears faults after a voltage fault | stop() waits for a one-shot | start again |
 * | clearFaults() | clears faults | only in Ready | none |
 * | runAutomaticFaultDetection(), runManualFaultDetection() | setting (VBIAS on, FORCE- open for a short time), clears faults | automatic only up to 100 us RC | ends by itself |
 * | registerReadbackTest() | setting (low threshold LSB for a short time) | only in Ready | ends by itself |
 * | readSample() | clears DRDY, no write | not in Fault | none |
 * | readRegister(), readRegisters(), dumpRegisters() | clears DRDY if 01h or 02h is read, no write | only in Ready or Fault | none |
 * | dataReady(), probe(), readConfiguration(), readFaultStatus(), readFaultThresholdsRaw(), readFaultThresholdsResistance(), readFaultThresholdsTemperature() | read | | |
 * | invalidateDeviceState(), setOfflineThreshold(), setRtdConfig() | cached, no traffic | | |
 */
class MAX31865 final
{
public:
    /** @brief Construct inert in Uninitialized state without callbacks. */
    MAX31865();
    /** @brief Destroy with zero callbacks and zero device I/O. */
    ~MAX31865();

    MAX31865(const MAX31865 &) = delete;
    MAX31865 &operator=(const MAX31865 &) = delete;
    MAX31865(MAX31865 &&) = delete;
    MAX31865 &operator=(MAX31865 &&) = delete;

    /**
     * @brief Bind a validated borrowed transport and apply the startup image.
     * @return Complete status. Invalid input performs no callback. A valid
     * binding remains available for recover() after an I/O failure.
     * @note `config.powerReadyDelayMs` is one explicit pre-protocol sleep and
     * is not charged to `config.defaultOperationTimeoutMs`; total begin wall
     * time can include that delay plus one bounded protocol deadline.
     * @note The chip has no ID register. Ready proves that something kept the
     * written settings, not that it is a MAX31865. If all settings are zero
     * (2- or 4-wire, 60 Hz, bias off, both thresholds 0), a bus that reads only
     * zeros looks the same. Each call that writes such settings therefore
     * first writes AAh to the low threshold LSB and reads it back. With these
     * settings, probe(), readConfiguration(), the threshold reads, both fault
     * detection runs, stop() and a readSample() in Ready do not notice a chip
     * that is lost after this check. A sample read during a conversion and
     * registerReadbackTest() do. With any settings, readFaultStatus() cannot
     * tell "no fault" from a bus that reads zeros.
     */
    MAX31865Status begin(const MAX31865BeginConfig &config);
    /** @brief Zero-I/O, idempotent unbind restoring constructor defaults. */
    void end();

    /** @return Current stable hardware lifecycle; performs no callback. */
    MAX31865State state() const;
    /** @return Complete terminal status of the last public operation. */
    MAX31865Status lastOperationStatus() const;
    /** @return Zero-I/O passive health and lifetime-counter snapshot. */
    MAX31865Health health() const;
    /** @brief Clear lifetime/observation counters without changing state. */
    void clearLifetimeCounters();
    /** @brief Set a nonzero passive-health failure threshold. */
    MAX31865Status setOfflineThreshold(uint8_t threshold);
    /** @return Stored default whole-operation timeout in milliseconds. */
    uint32_t defaultOperationTimeoutMs() const;

    /**
     * @brief Advance only elapsed-time readiness/overrun bookkeeping.
     * @param nowMs Caller timestamp on the same modulo-2^32 timebase as the
     * transport clock. This method performs no callback and never reads DRDY.
     * @note Overruns estimate missed nominal periods. A nominal deadline
     * alone cannot prove freshness after a late continuous read.
     * When DRDY is absent, call at least once per signed half-range
     * (less than 2^31 ms, about 24.9 days) so modulo target ordering remains
     * unambiguous.
     */
    void tick(uint32_t nowMs);

    /**
     * @brief Read-only raw writable-image probe that preserves counters and
     * lastOperationStatus(). A mismatch invalidates observed configuration.
     * @param[out] out Committed only after all required reads succeed.
     * @note Unlike devices with an ID register, MAX31865 identity can only be
     * inferred from verified register behavior. This probe performs no write.
     */
    MAX31865Status probe(MAX31865DeviceInfo &out);
    /**
     * @brief Probe with an explicit nonzero whole-operation deadline.
     * @param[out] out Committed only after every required read succeeds.
     * @param timeoutMs Nonzero deadline shared by the complete probe.
     * @note Like probe(out), this overload preserves health counters and
     * lastOperationStatus().
     */
    MAX31865Status probe(MAX31865DeviceInfo &out, uint32_t timeoutMs);
    /**
     * @brief Explicit tracked recovery that reapplies the complete desired image.
     * @param timeoutMs Nonzero whole-operation deadline.
     * @note MAX31865 has no software-reset command or RESET pin. Recovery
     * establishes CS high and normally waits to discard an armed one-shot.
     * That wait lasts 55 or 66 ms from the trigger, rounded up to the clock
     * step plus one step. A new object cannot know this time. begin() then
     * relies on CONFIG D5, which the chip clears at the end.
     * With wired DRDY and a confirmed trigger, it skips the wait only if
     * two consecutive reads show CONFIG 00h, high threshold FFFFh and low
     * threshold 0000h.
     * If DRDY stays high, the wait ends like in dataReady().
     * It ignores only D0 of each threshold LSB. Recovery restores and verifies
     * the desired idle settings. It never publishes a sample or restarts
     * acquisition.
     */
    MAX31865Status recover(uint32_t timeoutMs);
    /**
     * @brief Tell the driver that the chip can have lost its settings.
     * @return Ok, or NotInitialized without a transport.
     * @note Call it after the chip lost power or could have, also while a
     * conversion is armed. It performs no callback. The state becomes Fault,
     * the cached fault status is dropped and an armed conversion is given up.
     * Only probe(), the raw reads, recover() and end() continue. If a one-shot
     * was armed, recover() first waits until it is over, because a chip that
     * did not restart is still converting.
     */
    MAX31865Status invalidateDeviceState();

    /** @name Typed configuration, legal only in Ready. */
    /** @{ */
    MAX31865Status applyConfiguration(
        const MAX31865DeviceConfig &config,
        uint32_t timeoutMs);
    /**
     * @brief Read and decode the live CONFIG and threshold registers.
     * @param[out] out Live values, committed only when the read succeeds.
     * @param timeoutMs Nonzero whole-operation deadline.
     * @note Success says that the read worked. If the values differ from the
     * desired settings (D0 of each threshold LSB is ignored), for example after
     * a chip reset, the state becomes Fault and recover() restores them.
     */
    MAX31865Status readConfiguration(
        MAX31865Settings &out,
        uint32_t timeoutMs);
    /**
     * @return Settings that recover() writes; legal in every state, zero I/O.
     * They come from begin() or from the last setting call whose settings the
     * chip confirmed. Such a call can still return an error of a later step.
     */
    MAX31865DeviceConfig desiredConfiguration() const;
    MAX31865Status configureMeasurement(
        MAX31865WireMode wireMode,
        MAX31865Filter filter,
        uint32_t timeoutMs);
    MAX31865Status setBias(bool enabled, uint32_t timeoutMs);
    MAX31865Status setWireMode(MAX31865WireMode mode, uint32_t timeoutMs);
    MAX31865Status setFilter(MAX31865Filter filter, uint32_t timeoutMs);
    /**
     * @brief Replace local RTD scaling/curve configuration without device I/O.
     * @note Legal only in Ready. Raw device thresholds are unchanged.
     */
    MAX31865Status setRtdConfig(const MAX31865RtdConfig &config);
    /** @return Current local RTD scaling configuration; zero I/O. */
    MAX31865RtdConfig rtdConfig() const;
    /** @} */

    /** @name Bounded conversion control. */
    /** @{ */
    /**
     * @brief Enable VBIAS, settle, flush stale DRDY, and start auto conversion.
     * @note Without DRDY, the first result needs 56 ms at 60 Hz or 67 ms at
     * 50 Hz. Each consumed RTD frame delays fresh reads by at least 19 or
     * 22 ms respectively, including a 1 ms clock guard. Some conversions
     * may be skipped. Wired DRDY remains authoritative when available.
     */
    MAX31865Status startContinuous(uint32_t timeoutMs);
    /** @brief Enable/settle VBIAS, flush stale DRDY, and trigger one one-shot. */
    MAX31865Status triggerSingleConversion(uint32_t timeoutMs);
    /**
     * @brief Disable conversion and restore the configured idle VBIAS state.
     * @note A one-shot already committed by a CS rising edge cannot be cancelled
     * authoritatively. When one is still armed, stop waits for a proven result,
     * discards it, and returns Ready only after a proven normally-off CONFIG
     * write. A protected-input voltage fault can halt the ADC beyond the normal
     * 55/66 ms maximum; DeviceFault/timeout then preserves the quarantine for a
     * later stop() or recover() call.
     * @note If the result was discarded but the idle CONFIG write failed, the
     * state is Fault: VBIAS can still be on and only recover() continues.
     * @note After a DrdyTimeout, or if DRDY stays high that long during this
     * call, stop() gives up the result and compares the settings in the chip.
     * It also compares them if the discarded result is 0000h. Other settings,
     * for example after a chip restart, end in RegisterVerifyFailed and Fault.
     * recover() then restores them. A stop() in continuous mode without a
     * DrdyTimeout reads nothing and compares nothing.
     */
    MAX31865Status stop(uint32_t timeoutMs);
    /** @} */

    /**
     * @name Synchronous sampling.
     * A result frame 0000h or 0001h or a fault byte FFh can come from a missing
     * or restarted chip. The call then reads CONFIG and the thresholds, two
     * more short frames. If they differ from what the chip must hold, the
     * result is RegisterVerifyFailed, no sample is given and the state is
     * Fault. Call recover(). If this check of a one-shot result fails itself,
     * the state is Fault too. A good chip gives such a frame with a shorted
     * sensor or before its first conversion, and keeps its state.
     *
     * A chip that restarts in Ready is not noticed here: the next conversions
     * run with the power-on thresholds. probe() notices it. After a voltage
     * fault poll() reads no result, so call recover() instead of stop() if the
     * chip could have restarted.
     */
    /** @{ */
    /**
     * @brief Check readiness exactly once.
     * @note DRDY is readiness-authoritative when provided. If it remains high
     * after the maximum horizon, one bounded FAULT_STATUS read checks for a
     * latched D2 voltage fault. D2 can outlast the ADC halt. Without DRDY,
     * the driver uses elapsed timing and the same D2 check. Output is
     * preserved on failure.
     * @note If DRDY stays high without D2, the wait ends with DrdyTimeout after
     * two of the longest conversions plus one clock step. With a 1 ms clock and
     * a 60/50 Hz notch that is 111/133 ms after the start of a one-shot,
     * 74/88 ms after startContinuous() and 37/43 ms after the last read result.
     * A readSample() that comes too early for a new result does not move this
     * limit, a later one does. Regular readSample() calls therefore hide a
     * broken pin. The limit also ends poll(), readSingle() and readOneShot().
     * The state stays Converting until stop() or recover(). A result that still
     * comes is read.
     */
    MAX31865Status dataReady(bool &out);
    /**
     * @brief Check readiness once with an explicit nonzero I/O deadline.
     * @param[out] out Committed only on success.
     * @param timeoutMs Nonzero deadline for GPIO/SPI callbacks in this check.
     */
    MAX31865Status dataReady(bool &out, uint32_t timeoutMs);
    /** @brief Check once and consume one fresh armed conversion. */
    MAX31865Status poll(
        MAX31865Sample &out,
        const MAX31865ReadOptions *options = nullptr);
    /**
     * @brief Poll once with an explicit nonzero whole-operation deadline.
     * @param[out] out Committed only for an acquired frame (including a
     * DeviceFault frame); otherwise preserved.
     * @param timeoutMs Nonzero deadline shared by readiness, data, and cleanup.
     * @param options Optional caller metadata copied only with a frame.
     */
    MAX31865Status poll(
        MAX31865Sample &out,
        uint32_t timeoutMs,
        const MAX31865ReadOptions *options = nullptr);
    /**
     * @brief Read RTD registers immediately without a freshness check.
     * @warning This can return the previous conversion. It is legal while
     * Converting only for continuous mode. Without DRDY, consuming a frame
     * restarts the delay for subsequent fresh reads even if its code repeats.
     */
    MAX31865Status readSample(
        MAX31865Sample &out,
        const MAX31865ReadOptions *options = nullptr);
    /**
     * @brief Read immediately with an explicit nonzero I/O deadline.
     * @param[out] out Preserved unless a complete RTD frame is committed.
     * @param timeoutMs Nonzero deadline shared by required register reads.
     * @param options Optional caller metadata copied only with a frame.
     */
    MAX31865Status readSample(
        MAX31865Sample &out,
        uint32_t timeoutMs,
        const MAX31865ReadOptions *options = nullptr);
    /**
     * @brief Wait within one deadline and consume an already armed result.
     * @param[out] out Committed only for an acquired frame (including a
     * DeviceFault frame); otherwise preserved.
     * @param timeoutMs Zero performs one readiness check without sleeping and
     * returns NoData unless the result is already ready; otherwise the nonzero
     * readiness/data/cleanup deadline.
     * @param options Optional caller metadata copied only with a frame.
     */
    MAX31865Status readSingle(
        MAX31865Sample &out,
        uint32_t timeoutMs,
        const MAX31865ReadOptions *options = nullptr);
    /**
     * @brief Trigger, wait for, read, and restore idle VBIAS under one deadline.
     * @note A readiness timeout leaves the conversion armed so readSingle() or
     * stop() can finish it without accepting a stale result.
     */
    MAX31865Status readOneShot(
        MAX31865Sample &out,
        uint32_t timeoutMs,
        const MAX31865ReadOptions *options = nullptr);
    /** @} */

    /** @name Fault status, fault cycles, and thresholds. */
    /** @{ */
    /**
     * @brief Read/decode latched fault status; asserted bits return DeviceFault.
     * @note FFh is also what a bus without a chip can give. The call then
     * compares the settings as the sampling calls do.
     * @note In continuous mode without DRDY, observing a voltage fault
     * suspends elapsed overrun estimates. The first subsequent observation
     * of D2 clear restarts the full first-conversion wait.
     * @param[out] out Committed on success or DeviceFault.
     * @param timeoutMs Zero permits one immediate attempt; otherwise the
     * nonzero whole-operation deadline.
     */
    MAX31865Status readFaultStatus(
        MAX31865FaultStatus &out,
        uint32_t timeoutMs);
    /** @brief Request a latch clear with the isolated D1 command in Ready. */
    MAX31865Status clearFaults(uint32_t timeoutMs);
    /**
     * @brief Clear stale faults and run one fresh automatic fault cycle.
     * @note Rejected before I/O when the configured external RC time constant is
     * greater than 100 us, for which the data sheet recommends manual timing.
     * @note After a transient command may commit, deadline expiry permits one
     * no-wait restore attempt; output is committed only after restore succeeds.
     */
    MAX31865Status runAutomaticFaultDetection(
        MAX31865FaultStatus &out,
        uint32_t timeoutMs);
    /**
     * @brief Clear stale faults and run both manual fault-detection phases.
     * @note Waits for both internal step-1 phases and then at least five complete
     * configured external RC time constants before issuing manual step 2. A
     * split settling wait rechecks the deadline after the yielding sleep.
     * @note An expired no-wait cleanup never advances FORCE- before that timing;
     * unresolved step 1 remains Fault until recover(timeout) completes it.
     */
    MAX31865Status runManualFaultDetection(
        MAX31865FaultStatus &out,
        uint32_t timeoutMs);

    /**
     * @brief Set ordered 15-bit thresholds under one nonzero deadline.
     * @note Equal low and high codes are allowed. Rev. 3 gives conflicting
     * comparisons at exact equality (pp. 11-12, 16, 22-23).
     */
    MAX31865Status setFaultThresholdsRaw(
        const MAX31865FaultThresholds &thresholds,
        uint32_t timeoutMs);
    /**
     * @brief Read raw thresholds; preserves out on any failure.
     * @note Success says that the read worked. If the values differ from the
     * desired settings (D0 of each threshold LSB is ignored), for example after
     * a chip reset, the state becomes Fault and recover() restores them. The
     * two calls below do the same.
     */
    MAX31865Status readFaultThresholdsRaw(
        MAX31865FaultThresholds &out,
        uint32_t timeoutMs);
    /** @brief Set finite, nonnegative, ordered resistance thresholds. */
    MAX31865Status setFaultThresholdsResistance(
        float lowOhms,
        float highOhms,
        uint32_t timeoutMs);
    /** @brief Read resistance thresholds; preserves both outputs on failure. */
    MAX31865Status readFaultThresholdsResistance(
        float &lowOhms,
        float &highOhms,
        uint32_t timeoutMs);
    /** @brief Set ordered in-domain CVD temperature thresholds. */
    MAX31865Status setFaultThresholdsTemperature(
        float lowC,
        float highC,
        uint32_t timeoutMs);
    /**
     * @brief Read temperature thresholds; preserves both outputs on failure.
     * @note Thresholds outside the temperature range, such as the power-on
     * values, give an error. The state becomes Fault then too if they differ
     * from the desired settings.
     */
    MAX31865Status readFaultThresholdsTemperature(
        float &lowC,
        float &highC,
        uint32_t timeoutMs);
    /** @} */

    /**
     * @name Register diagnostics
     * The three raw reads are legal in Ready and Fault, every other call only
     * in Ready. A raw read returns what the bus gives and judges nothing: it
     * changes neither the state nor `configurationKnown`. In Fault the values
     * prove nothing about the settings, and only recover() leaves this state.
     * If a read of 01h or 02h takes the result of an armed one-shot, recover()
     * waits up to two conversion times from its start.
     */
    /** @{ */
    /**
     * @brief Read one register for diagnostics.
     * @param address Register address 00h..07h.
     * @param[out] out Committed only after a complete successful frame.
     * @param timeoutMs Zero permits one immediate attempt; otherwise the
     * nonzero whole-operation deadline.
     * @note Reading RTD_MSB or RTD_LSB acknowledges readiness and drives DRDY
     * high, so this is not acquisition-neutral.
     */
    MAX31865Status readRegister(
        uint8_t address,
        uint8_t &out,
        uint32_t timeoutMs);
    /**
     * @brief Read one contiguous diagnostic register span.
     * @param startAddress First register address 00h..07h.
     * @param[out] out Caller buffer preserved on failure.
     * @param length Number of contiguous bytes, bounded by the register map.
     * @param timeoutMs Must be nonzero when length is greater than one; zero is
     * accepted only for a one-byte immediate attempt.
     * @note Any span containing RTD_MSB or RTD_LSB acknowledges readiness and
     * drives DRDY high, even when the caller discards those bytes.
     */
    MAX31865Status readRegisters(
        uint8_t startAddress,
        uint8_t *out,
        size_t length,
        uint32_t timeoutMs);
    /**
     * @brief Apply one persistent writable byte through the typed image engine.
     * @note CONFIG writes reject automatic conversion (D6) and command bits
     * D5 and D3:D1. Use the typed conversion and fault operations.
     */
    MAX31865Status writeRegister(
        uint8_t address,
        uint8_t value,
        uint32_t timeoutMs);
    /**
     * @brief Apply through the image engine and add target diagnostic readback.
     * @param address Persistent writable address (CONFIG or threshold byte).
     * @param value Candidate persistent value. For CONFIG, automatic conversion
     * (D6) and command bits D5 and D3:D1 must be zero.
     * @param[out] readBack Committed only after apply, full-image verification,
     * and the final target read all succeed.
     * @param timeoutMs Nonzero deadline shared by apply and verification.
     */
    MAX31865Status writeRegisterVerified(
        uint8_t address,
        uint8_t value,
        uint8_t &readBack,
        uint32_t timeoutMs);
    /**
     * @brief Read all eight registers and build a named dump transactionally.
     * @warning Reading RTD address 01h/02h acknowledges DRDY and can consume a
     * pending readiness indication. During a conversion it returns Busy.
     */
    MAX31865Status dumpRegisters(
        MAX31865RegisterDump *out,
        size_t capacity,
        size_t &count,
        uint32_t timeoutMs);
    /**
     * @brief Restore defined writable POR fields and request a fault clear.
     * @note This operation writes only CONFIG and thresholds. Verification
     * ignores threshold LSB D0. A persistent voltage fault can reassert
     * immediately.
     */
    MAX31865Status restoreWritableDefaults(uint32_t timeoutMs);
    /**
     * @brief Destructive threshold-byte write/read/restore communication test.
     * @note A committed pattern receives one no-wait restore attempt after
     * deadline expiry; readBack is published only after restore verification.
     * @note A wrong readback with all settings zero ends in Fault, because the
     * restore then proves nothing.
     */
    MAX31865Status registerReadbackTest(
        uint8_t &readBack,
        uint32_t timeoutMs);
    /** @} */

    /** @name Local status-returning conversion helpers; no callbacks. */
    /** @{ */
    static MAX31865Status codeToRatio(uint16_t code, float &out);
    MAX31865Status codeToResistance(uint16_t code, float &out) const;
    MAX31865Status resistanceToCode(float resistanceOhms, uint16_t &out) const;
    MAX31865Status resistanceToTemperature(float resistanceOhms, float &out) const;
    MAX31865Status temperatureToResistance(float temperatureC, float &out) const;
    MAX31865Status temperatureToCode(float temperatureC, uint16_t &out) const;
    /** @return Maximum one-shot conversion duration for the desired filter. */
    uint32_t singleConversionTimeMs() const;
    /** @return Later continuous period rounded up to ms, excluding the clock guard. */
    uint32_t continuousConversionTimeMs() const;
    /** @return Ceil(10.5 * external RC) + 1 ms, saturated to uint32_t. */
    uint32_t biasSettleTimeUs() const;
    /** @return Decoded documented D7:D2 fault bits. */
    static MAX31865FaultStatus decodeFaultStatus(uint8_t raw);
    /** @} */

private:
    MAX31865Status validateTransport(const MAX31865Transport &transport) const;
    MAX31865Status validateDeviceConfig(const MAX31865DeviceConfig &config) const;
    MAX31865Status validateRtdConfig(const MAX31865RtdConfig &config) const;
    MAX31865Status validateTimeout(uint32_t timeoutMs, bool allowZero) const;
    MAX31865Status requireReady() const;
    MAX31865Status requireOperational() const;
    MAX31865Status requireRawRead() const;

    MAX31865OperationContext makeOperation(uint32_t timeoutMs) const;
    MAX31865OperationContext beginCleanup(
        MAX31865OperationContext &operation,
        MAX31865Status &primary) const;
    MAX31865Status keepFirstError(
        const MAX31865Status &first,
        MAX31865OperationContext &operation) const;
    uint32_t deadlineRemainingMs(const MAX31865OperationContext &operation) const;
    bool deadlineExpired(const MAX31865OperationContext &operation) const;
    MAX31865Status sleepWithinDeadline(
        uint32_t delayUs,
        MAX31865OperationContext &operation,
        MAX31865Error timeoutCode);
    MAX31865Status sleepOneClockStep(
        MAX31865OperationContext &operation,
        MAX31865Error timeoutCode);
    bool sleepIsPlausible(uint32_t elapsed, uint32_t requestedMs) const;

    MAX31865Status synchronizeChipSelect(MAX31865OperationContext &operation);
    MAX31865Status openSession(
        MAX31865BusSession &session,
        MAX31865OperationContext &operation);
    MAX31865Status transferInSession(
        MAX31865BusSession &session,
        const uint8_t *tx,
        uint8_t *rx,
        size_t length,
        MAX31865OperationContext &operation);
    MAX31865Status closeSession(
        MAX31865BusSession &session,
        MAX31865OperationContext &operation);
    MAX31865Status transact(
        const uint8_t *tx,
        uint8_t *rx,
        size_t length,
        MAX31865OperationContext &operation);

    MAX31865Status readRegistersInternal(
        uint8_t startAddress,
        uint8_t *out,
        size_t length,
        MAX31865OperationContext &operation);
    MAX31865Status writeRegistersInternal(
        uint8_t startAddress,
        const uint8_t *values,
        size_t length,
        MAX31865OperationContext &operation);
    MAX31865Status readPersistentImage(
        uint8_t &config,
        uint8_t thresholds[4],
        MAX31865OperationContext &operation);
    bool matchesDesiredImage(
        uint8_t config,
        const uint8_t thresholds[4]) const;
    MAX31865Status readThresholdBytes(
        uint8_t (&bytes)[4],
        MAX31865OperationContext &operation);
    MAX31865Status verifyDesiredImage(MAX31865OperationContext &operation);
    MAX31865Status provePresence(MAX31865OperationContext &operation);
    MAX31865Status applyConfigurationInternal(
        const MAX31865DeviceConfig &config,
        MAX31865OperationContext &operation);
    MAX31865Status prepareRegisterWriteCandidate(
        uint8_t address,
        uint8_t value,
        MAX31865DeviceConfig &out) const;
    MAX31865Status faultThresholdCodeToTemperature(
        uint16_t code,
        float &out) const;
    MAX31865Status writeRuntimeConfig(
        bool bias,
        bool continuous,
        uint8_t commandBits,
        MAX31865OperationContext &operation);

    MAX31865Status clearFaultsInternal(MAX31865OperationContext &operation);
    MAX31865Status confirmSettings(MAX31865OperationContext &operation);
    MAX31865Status readFaultRegister(
        MAX31865FaultStatus &out,
        MAX31865OperationContext &operation);
    MAX31865Status readFaultStatusInternal(
        MAX31865FaultStatus &out,
        MAX31865OperationContext &operation);
    MAX31865Status waitForFaultCycle(
        MAX31865OperationContext &operation);
    MAX31865Status restoreAfterFaultCycle(
        MAX31865Status primary,
        MAX31865OperationContext &operation,
        const char *failureMessage);
    MAX31865Status resolveFaultCycleInternal(
        MAX31865OperationContext &operation);
    MAX31865Status flushRtdReadyState(MAX31865OperationContext &operation);
    MAX31865Status dataReadyInternal(
        bool &out,
        MAX31865OperationContext &operation);
    MAX31865Status waitForReadyInternal(MAX31865OperationContext &operation);
    MAX31865Status startContinuousInternal(MAX31865OperationContext &operation);
    MAX31865Status triggerSingleInternal(MAX31865OperationContext &operation);
    MAX31865Status stopInternal(MAX31865OperationContext &operation);
    MAX31865Status restoreIdleAfterPrimaryFailure(
        MAX31865Status primary,
        MAX31865OperationContext &operation);
    MAX31865Status restoreIdleAfterConsumedOneShot(
        const MAX31865Status &primary,
        MAX31865OperationContext &operation);
    MAX31865Status readSampleInternal(
        MAX31865Sample &out,
        const MAX31865ReadOptions *options,
        bool fresh,
        MAX31865OperationContext &operation);
    bool conversionArmed() const;
    void disarmConversion();
    void scheduleFirstResult();
    uint32_t guardedWaitMs(uint32_t waitMs) const;
    void updateTimedReadiness(uint32_t nowMs);
    MAX31865Status updateTimedHalt(
        bool halted, MAX31865OperationContext &operation);
    void commitSample(MAX31865Sample &out, MAX31865Sample &candidate);

    MAX31865Status finishOperation(
        const MAX31865Status &status,
        MAX31865TrackingOutcome tracking,
        const MAX31865OperationContext &operation);
    MAX31865TrackingOutcome trackingFor(
        const MAX31865Status &status,
        bool trackedSuccess) const;
    bool isTrackedFailure(MAX31865Error error) const;
    void recordFaultObservation(const MAX31865FaultStatus &fault);
    MAX31865FaultStatus observeFaultStatus(uint8_t raw);
    MAX31865DriverState derivedDriverState() const;
    void enterFault();
    void resetLocalState();

    MAX31865Transport _transport;
    MAX31865DeviceConfig _desiredConfig;
    MAX31865RtdConfig _rtdConfig;
    bool _configurationKnown;
    bool _continuous;
    bool _oneShotArmed;
    bool _oneShotCommitPending;
    bool _oneShotCommitUncertain;
    bool _inheritedOneShot50Hz; // Found running with the slower notch.
    bool _readyLatched; // A nominal result is pending, possibly still guarded.
    bool _resultMissing; // The last wait gave no result of a conversion.
    bool _timedReadinessHalted;
    bool _readGuardActive;
    bool _chipSelectUncertain;
    uint32_t _readGuardUntilMs;
    uint32_t _nextReadyMs;
    uint32_t _defaultOperationTimeoutMs;
    uint32_t _clockResolutionMs;
    MAX31865State _state;
    MAX31865Status _lastOperation;
    uint8_t _offlineThreshold;
    uint8_t _consecutiveFailures;
    uint32_t _sampleCounter;

    uint32_t _trackedSuccessCount;
    uint32_t _trackedFailureCount;
    uint32_t _sampleFrameAttemptCount;
    uint32_t _sampleFrameSuccessCount;
    uint32_t _sampleFrameFailureCount;
    uint32_t _noDataCount;
    uint32_t _droppedSampleCount;
    uint32_t _overrunCount;
    uint32_t _busLockTimeoutCount;
    uint32_t _busLockFailureCount;
    uint32_t _spiTransferFailureCount;
    uint32_t _chipSelectFailureCount;
    uint32_t _gpioFailureCount;
    uint32_t _drdyTimeoutCount;
    uint32_t _operationTimeoutCount;
    uint32_t _faultObservationCount;
    uint32_t _thresholdFaultObservationCount;
    uint32_t _referenceFaultObservationCount;
    uint32_t _voltageFaultObservationCount;

    bool _hasLastFaultStatus;
    uint8_t _lastFaultStatus;
    bool _hasLastOkMs;
    bool _hasLastErrorMs;
    bool _hasLastSampleTimestamp;
    uint32_t _lastOkMs;
    uint32_t _lastErrorMs;
    uint32_t _lastSampleTimestampUs;
};
