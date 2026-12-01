// Source-audit probe for the v6.0.1 HAL. Only the registers are simulated.
#include "support/TestHarness.h"

namespace {

struct UpdateBit {
    const unsigned &startCommand;
    unsigned acknowledgeOnRead = 1;
    unsigned reads = 0;
    bool pending = false;
    bool sawStartWhileUpdating = false;

    void operator=(bool value) { pending = value; }
    explicit operator bool()
    {
        ++reads;
        sawStartWhileUpdating |= (startCommand != 0U);
        if (reads == acknowledgeOnRead) {
            pending = false;
        }
        return pending;
    }
};

struct spi_dev_t {
    struct {
        unsigned usr = 0;
        UpdateBit update{usr};
    } cmd;
};

struct spi_hal_context_t {
    spi_dev_t *hw;
};

// The upstream S2 apply-config helper has an unused hardware argument.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "sdk_spi_start.h"
#pragma GCC diagnostic pop

bool observeStart(unsigned acknowledgeOnRead)
{
    spi_dev_t hw{};
    spi_hal_context_t hal{&hw};
    hw.cmd.update.acknowledgeOnRead = acknowledgeOnRead;
    spi_hal_user_start(&hal);
    CHECK_EQ(1U, hw.cmd.usr);
    CHECK(!hw.cmd.update.sawStartWhileUpdating);
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    CHECK_EQ(acknowledgeOnRead, hw.cmd.update.reads);
#else
    CHECK_EQ(0U, hw.cmd.update.reads);
#endif
    return true;
}

} // namespace

int main()
{
    const max31865_test::TestCase tests[] = {
        {"immediate configuration acknowledgement", [] { return observeStart(1); }},
        {"withhold acknowledgement for 32 reads", [] { return observeStart(33); }},
    };
    return max31865_test::runTests(tests, sizeof(tests) / sizeof(tests[0]));
}
