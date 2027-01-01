// Diagnostic console of the MAX31865. The same source runs on the board and in the PC test.
#pragma once

#include "MAX31865/MAX31865.h"

#include "testkit/testkit_console.h"

/** What the main program tells about its board and its build. */
struct Max31865Board
{
    testkit::Port &port;
    const char *commit; ///< 40 digits or "unknown".
    const char *clean;  ///< "yes", "no" or "unknown".
    MAX31865Pins pins;
    uint32_t spiClockHz;
};

/** One object per program, because the rows of the table reach it through a pointer. */
class Max31865Console final
{
public:
    explicit Max31865Console(const Max31865Board &mainBoard);

    /** Starts the chip. `wired` is the result of the SPI and pin setup, an error of it is the answer of `init`. */
    void start(const MAX31865BeginConfig &startConfig, const MAX31865Status &wired);
    /** One turn of the loop. */
    void poll();
    /** For the PC test. */
    static const testkit::Row *table(size_t &rows);

    // For the rows.
    const Max31865Board board;
    const testkit::Identity identity;
    testkit::Console console;
    MAX31865 driver;
    MAX31865BeginConfig config; ///< Settings of `init`, with the transport of the main program.
    MAX31865Status setup;
    uint32_t timeoutMs = 0U;       ///< Limit of one driver call.
    testkit::Call *call = nullptr; ///< The command whose driver call may sleep.
    uint32_t heardMs = 0U;         ///< Last time that the console could read a line.
    bool isJob = false;
};
