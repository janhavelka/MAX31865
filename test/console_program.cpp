// The shipped console with the driver and the chip model as a program on stdin and stdout, in real time. The hardware
// runner tests it like a board, see tools/run_native_hil_tests.py.
// Use: program <file> [other]. The file gets one line for the settings after the start and one for each change.
// other: a board with other start settings and with the DRDY pin.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "common/Max31865Console.h"
#include "common/testkit/testkit_program.h"
#include "support/ScriptedMax31865Transport.h"

using namespace max31865_test;

namespace {

/** The chip model follows the clock of this PC. */
class ModelPort final : public testkit::ProgramPort {
public:
    explicit ModelPort(ScriptedMax31865Transport &scripted) : _scripted(scripted) {}

    uint32_t now() override
    {
        const uint32_t ms = ProgramPort::now() - _start;
        const uint64_t us = uint64_t{ms} * 1000U;
        if (us > _scripted.timeUs()) { // a short delay of the driver takes no time here, so the model can be ahead
            _scripted.advanceTimeUs(us - _scripted.timeUs());
        }
        _scripted.resetLog(); // nobody reads it, and it is short
        return ms;
    }

private:
    ScriptedMax31865Transport &_scripted;
    const uint32_t _start = ProgramPort::now();
};

/** All that a run can change: the state, the registers of the chip, then the values that only driver and console have. */
std::string settings(const Max31865DeviceModel &chip, const Max31865Console &app)
{
    const MAX31865RtdConfig rtd = app.driver.rtdConfig();
    char text[300];
    (void)std::snprintf(
        text, sizeof(text), "%s %02x %02x%02x %02x%02x wires=%u rtd=%g,%g,%u,%g,%g cvd=%g,%g,%g offline=%u timeout=%u",
        max31865StateName(app.driver.state()), chip.registerValue(0U), chip.registerValue(3U), chip.registerValue(4U), chip.registerValue(5U), chip.registerValue(6U),
        static_cast<unsigned>(app.driver.desiredConfiguration().wireMode), static_cast<double>(rtd.referenceResistorOhms),
        static_cast<double>(rtd.nominalResistanceOhms), static_cast<unsigned>(rtd.inputFilterTimeConstantUs),
        static_cast<double>(rtd.minimumTemperatureC), static_cast<double>(rtd.maximumTemperatureC),
        static_cast<double>(rtd.coefficients.a), static_cast<double>(rtd.coefficients.b), static_cast<double>(rtd.coefficients.c),
        static_cast<unsigned>(app.driver.health().offlineThreshold), static_cast<unsigned>(app.timeoutMs));
    return text;
}

} // namespace

int main(int argc, char **argv)
{
    std::FILE *const file = argc > 1 ? std::fopen(argv[1], "w") : nullptr;
    if (file == nullptr) {
        return 2;
    }
    const bool isOther = argc > 2 && std::strcmp(argv[2], "other") == 0;

    static ScriptedMax31865Transport scripted;
    static ModelPort port(scripted);
    static Max31865Console app(
        {port, "0123456789abcdef0123456789abcdef01234567", "yes", {12, 13, 11, 10, isOther ? 9 : MAX31865_PIN_UNUSED}, 1000000U});

    MAX31865BeginConfig config = max31865DefaultBeginConfig();
    config.transport = scripted.makeTransport(isOther, false, true);
    config.defaultOperationTimeoutMs = 250U;
    config.rtd.inputFilterTimeConstantUs = 1000U;
    config.initialDeviceConfig.wireMode = MAX31865WireMode::TwoWire; // for the chip the same as 4 wires, the runner must still put back a 2
    if (isOther) {
        config.initialDeviceConfig = {MAX31865WireMode::ThreeWire, MAX31865Filter::Hz50, true, {1000U, 20000U}};
        config.rtd.referenceResistorOhms = 402.5F;
        config.rtd.inputFilterTimeConstantUs = 100U;
        config.offlineThreshold = 3U;
        config.defaultOperationTimeoutMs = 1000U;
    }
    (void)scripted.device().enqueueSample(8990U); // about 25 C

    app.start(config, MAX31865Status::Ok());
    std::string last;
    port.run([&] {
        app.poll();
        const std::string now = settings(scripted.device(), app);
        if (now != last) {
            last = now;
            (void)std::fprintf(file, "%s\n", now.c_str());
            (void)std::fflush(file);
        }
    });
}
