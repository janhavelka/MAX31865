// Diagnostic console on Arduino. Its commands are in examples/common/Max31865Console.cpp, pins and components in
// examples/common/BoardConfig.h.
#include <Arduino.h>
#include <SPI.h>

#include "MAX31865/ArduinoBackend.h"
#include "MAX31865/MAX31865.h"
#include "../common/BoardConfig.h"
#include "../common/Max31865Console.h"
#include "../common/testkit/testkit_port.h"

// scripts/generate_version.py of the repository sets them.
#ifndef MAX31865_CLI_GIT_COMMIT
#define MAX31865_CLI_GIT_COMMIT "unknown"
#endif
#ifndef MAX31865_CLI_GIT_CLEAN
#define MAX31865_CLI_GIT_CLEAN "unknown"
#endif

namespace
{
testkit::BoardPort port;
MAX31865ArduinoBackend backend;
Max31865Console console(
    {port, MAX31865_CLI_GIT_COMMIT, MAX31865_CLI_GIT_CLEAN, board::pins(), board::SPI_CLOCK_HZ});

MAX31865Status setupTransport()
{
    const MAX31865Pins pins = board::pins();
    if (!SPI.begin(pins.sck, pins.miso, pins.mosi, MAX31865_PIN_UNUSED))
    {
        return MAX31865Status::Error(MAX31865Error::GpioFailed, "SPI.begin() failed");
    }
    const SPISettings settings(board::SPI_CLOCK_HZ, MSBFIRST, SPI_MODE1);
    const MAX31865Status status = max31865ArduinoBackendBind(backend, SPI, settings, board::SPI_CLOCK_HZ, pins);
    return status.ok() ? max31865ArduinoConfigureControlPins(backend) : status;
}
} // namespace

void setup()
{
    port.begin(board::SERIAL_BAUD);
    const MAX31865Status wired = setupTransport();

    MAX31865BeginConfig config = max31865DefaultBeginConfig();
    config.transport = max31865ArduinoTransport(backend);
    config.defaultOperationTimeoutMs = board::OPERATION_TIMEOUT_MS;
    config.initialDeviceConfig.wireMode = board::WIRE_MODE;
    config.initialDeviceConfig.filter = board::FILTER;
    config.rtd.referenceResistorOhms = board::REFERENCE_RESISTOR_OHMS;
    config.rtd.nominalResistanceOhms = board::RTD_NOMINAL_OHMS;
    config.rtd.inputFilterTimeConstantUs = board::INPUT_FILTER_RC_US;
    console.start(config, wired);
}

void loop()
{
    console.poll();
}
