#include "../Ath9kMac/Hardware/Families/AR9002/AR9002PowerOn.hpp"

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

using namespace Ath9k;
using namespace Ath9k::AR9002PowerOn;

struct FakeBus {
    uint32_t rtc = 0x31;
    uint32_t forceWake = 0;
    uint32_t host = 0;
    uint32_t reset = 0;
    uint32_t writtenOffsets[16] = {};
    uint32_t writtenValues[16] = {};
    uint32_t writes = 0;
    uint32_t delayedUs = 0;
    uint32_t failWriteAt = 0;
    bool stuckRTC = false;
    bool failRead = false;
};

static bool fakeRead(void *owner, uint32_t offset, uint32_t *value)
{
    FakeBus *bus = static_cast<FakeBus *>(owner);
    if (bus->failRead || offset != AR9002Reset::kRTCStatus || !value)
        return false;
    *value = bus->rtc;
    return true;
}

static bool fakeWrite(void *owner, uint32_t offset, uint32_t value)
{
    FakeBus *bus = static_cast<FakeBus *>(owner);
    if (!allowedWrite(offset, value) || bus->writes >= 16)
        return false;
    ++bus->writes;
    if (bus->failWriteAt == bus->writes)
        return false;
    bus->writtenOffsets[bus->writes - 1] = offset;
    bus->writtenValues[bus->writes - 1] = value;
    if (offset == AR9002Reset::kRTCForceWake)
        bus->forceWake = value;
    if (offset == AR9002Reset::kHostReset)
        bus->host = value;
    if (offset == AR9002Reset::kRTCReset) {
        bus->reset = value;
        if (!bus->stuckRTC)
            bus->rtc = (bus->rtc & ~0x0fU) | (value ? 0x02U : 0x01U);
    }
    return true;
}

static void fakeDelay(void *owner, uint32_t duration)
{
    FakeBus *bus = static_cast<FakeBus *>(owner);
    bus->delayedUs += duration;
}

static Bus busFor(FakeBus &fake)
{
    return {&fake, fakeRead, fakeWrite, fakeDelay};
}

int main()
{
    static_assert(kTimeoutUs == 100000, "bounded RTC wake delay");
    static_assert(kPollStepUs == 10, "bounded RTC polling interval");
    static_assert(allowedWrite(AR9002Reset::kRTCReset, 0), "RTC asserted");
    static_assert(allowedWrite(AR9002Reset::kRTCReset, 1), "RTC released");
    static_assert(!allowedWrite(AR9002Reset::kRTCPLLControl, 0x142c),
                  "PHY and PLL writes must be prohibited");
    static_assert(!allowedWrite(AR9002Reset::kRTCResetControl, 1),
                  "warm MAC reset is not enabled in version 0.0.9");
    static_assert(!allowedWrite(AR9002Reset::kHostReset, 0xffffffffU),
                  "arbitrary reset mask prohibited");

    FakeBus fake;
    Report report;
    auto bus = busFor(fake);
    assert(powerOn(bus, report) == Result::PoweredOn);
    assert(report.stage == Stage::Complete && report.touched);
    assert(report.initialRTC == 0x31 && report.finalRTC == 0x32);
    assert(report.polls == 1 && fake.delayedUs == 2);
    assert(fake.writes == 5);
    assert(fake.writtenOffsets[0] == AR9002Reset::kRTCForceWake &&
           fake.writtenValues[0] == 3);
    assert(fake.writtenOffsets[1] == AR9002Reset::kHostReset &&
           fake.writtenValues[1] == 1);
    assert(fake.writtenOffsets[2] == AR9002Reset::kRTCReset &&
           fake.writtenValues[2] == 0);
    assert(fake.writtenOffsets[3] == AR9002Reset::kHostReset &&
           fake.writtenValues[3] == 0);
    assert(fake.writtenOffsets[4] == AR9002Reset::kRTCReset &&
           fake.writtenValues[4] == 1);

    assert(shutdown(bus, report) == Result::ShutDown);
    assert(report.stage == Stage::Shutdown && report.finalRTC == 0x31);
    assert(fake.rtc == 0x31 && fake.reset == 0 && fake.host == 0x101);
    assert(fake.forceWake == 2 && fake.writes == 8);

    FakeBus already;
    already.rtc = 0x32;
    bus = busFor(already);
    assert(powerOn(bus, report) == Result::AlreadyAwake);
    assert(!report.touched && already.writes == 0);

    FakeBus sleeping;
    sleeping.rtc = 0x34;
    bus = busFor(sleeping);
    assert(powerOn(bus, report) == Result::NotShutdown);
    assert(!report.touched && sleeping.writes == 0);

    FakeBus invalid;
    invalid.rtc = 0xffffffffU;
    bus = busFor(invalid);
    assert(powerOn(bus, report) == Result::ReadFailure);
    assert(!report.touched && invalid.writes == 0);
    invalid.failRead = true;
    assert(powerOn(bus, report) == Result::ReadFailure);
    assert(!report.touched);

    FakeBus poisoned;
    poisoned.rtc = 0xdeadbeefU;
    bus = busFor(poisoned);
    assert(powerOn(bus, report) == Result::ReadFailure);
    assert(!report.touched && poisoned.writes == 0);

    FakeBus blocked;
    blocked.failWriteAt = 2;
    bus = busFor(blocked);
    assert(powerOn(bus, report) == Result::WriteFailure);
    assert(report.touched && report.stage == Stage::HostAHB);
    blocked.failWriteAt = 0;
    assert(shutdown(bus, report) == Result::ShutDown);

    FakeBus timeout;
    timeout.stuckRTC = true;
    bus = busFor(timeout);
    assert(powerOn(bus, report) == Result::WakeTimeout);
    assert(report.touched && report.polls == kTimeoutUs / kPollStepUs);
    assert(timeout.delayedUs == kTimeoutUs + 2);
    // Even a failed power-on retains a best-effort safe shutdown path.
    assert(shutdown(bus, report) == Result::ShutDown);

    Bus missing = busFor(fake);
    missing.write32 = nullptr;
    assert(powerOn(missing, report) == Result::InvalidBus);
    assert(!report.touched);
    assert(shutdown(missing, report) == Result::InvalidBus);
}
