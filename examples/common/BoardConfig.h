#pragma once

#include <Arduino.h>
#include <SPI.h>

#include "MAX31865/Config.h"

namespace board
{
// Example-only wiring. Review these pins against the actual ESP32-S2/S3 board
// and MAX31865 breakout before applying power.
static constexpr int32_t PIN_SCK = 12;
static constexpr int32_t PIN_MISO = 13;
static constexpr int32_t PIN_MOSI = 11;
static constexpr int32_t PIN_CS = 10;
static constexpr int32_t PIN_DRDY = MAX31865_PIN_UNUSED;

static constexpr uint32_t SERIAL_BAUD = 115200U;
static constexpr uint32_t SERIAL_WAIT_MS = 3000U;
static constexpr uint32_t SPI_CLOCK_HZ = 1000000U;
static constexpr uint32_t OPERATION_TIMEOUT_MS = 250U;

// Match the RTD wiring, mains notch and measured components to the board.
// The example uses 1000 us RC. The library default is 100 us.
static constexpr MAX31865WireMode WIRE_MODE = MAX31865WireMode::FourWire;
static constexpr MAX31865Filter FILTER = MAX31865Filter::Hz60;
static constexpr float REFERENCE_RESISTOR_OHMS = 400.0F;
static constexpr float RTD_NOMINAL_OHMS = 100.0F;
static constexpr uint32_t INPUT_FILTER_RC_US = 1000U;

static constexpr MAX31865Pins pins()
{
    return MAX31865Pins{
        PIN_SCK,
        PIN_MISO,
        PIN_MOSI,
        PIN_CS,
        PIN_DRDY};
}

inline bool beginSpi(SPIClass &spi, const MAX31865Pins &wiring)
{
    if (!spi.begin(wiring.sck, wiring.miso, wiring.mosi, MAX31865_PIN_UNUSED))
    {
        Serial.println("SPI setup failed");
        return false;
    }
    return true;
}

inline void beginSerial()
{
    Serial.begin(SERIAL_BAUD);
    const uint32_t startedMs = millis();
    while (!Serial &&
           static_cast<uint32_t>(millis() - startedMs) < SERIAL_WAIT_MS)
    {
        delay(10U);
    }
}
} // namespace board
