#include "../Ath9kMac/Hardware/Families/AR9002/AR9002WarmReset.hpp"

#include <assert.h>
#include <stdint.h>

using namespace Ath9k;
using namespace Ath9k::AR9002WarmReset;

struct FakeBus {
    uint32_t rtc = 2;
    uint32_t reset = 0;
    uint32_t host = 0;
    uint32_t sync = 0;
    uint32_t forceWake = 0;
    uint32_t writes = 0;
    uint32_t offsets[12] = {};
    uint32_t values[12] = {};
    uint32_t delayedUs = 0;
    uint32_t failWriteAt = 0;
    bool readFailure = false;
    bool stuckReset = false;
};

static bool readFake(void *context, uint32_t offset, uint32_t *out)
{
    FakeBus &f = *static_cast<FakeBus *>(context);
    if (!out || f.readFailure || !allowedRead(offset))
        return false;
    switch (offset) {
    case AR9002Reset::kRTCStatus: *out = f.rtc; break;
    case AR9002Reset::kRTCResetControl: *out = f.reset; break;
    case AR9002Reset::kHostReset: *out = f.host; break;
    case kSyncCause: *out = f.sync; break;
    default: return false;
    }
    return true;
}

static bool writeFake(void *context, uint32_t offset, uint32_t value)
{
    FakeBus &f = *static_cast<FakeBus *>(context);
    if (!allowedWrite(offset, value) || f.writes >= 12)
        return false;
    ++f.writes;
    if (f.writes == f.failWriteAt)
        return false;
    f.offsets[f.writes - 1] = offset;
    f.values[f.writes - 1] = value;
    if (offset == AR9002Reset::kRTCForceWake) f.forceWake = value;
    if (offset == AR9002Reset::kHostReset) f.host = value;
    if (offset == AR9002Reset::kRTCResetControl &&
        (!f.stuckReset || value != 0)) f.reset = value;
    return true;
}

static void delayFake(void *context, uint32_t us)
{
    static_cast<FakeBus *>(context)->delayedUs += us;
}

static Bus makeBus(FakeBus &fake)
{
    return {&fake, readFake, writeFake, delayFake};
}

int main()
{
    static_assert(kHoldUs == 100, "match Linux PCIe AR9002 reset hold time");
    static_assert(kTimeoutUs == 100000, "bounded MAC reset poll");
    static_assert(allowedWrite(AR9002Reset::kRTCResetControl, 1), "MAC warm assert");
    static_assert(!allowedWrite(AR9002Reset::kRTCResetControl, 2), "no MAC cold");
    static_assert(!allowedWrite(AR9002Reset::kRTCPLLControl, 0x142c), "no PLL");
    static_assert(!allowedWrite(0x402c, 0), "no interrupt enable changes");
    static_assert(!allowedWrite(AR9002Reset::kRTCReset, 0), "no RTC power reset");
    static_assert(!allowedRead(AR9002Reset::kRTCPLLControl), "no PLL reads in this bus");

    FakeBus ok;
    Report report;
    assert(run(makeBus(ok), report) == Result::Complete);
    assert(report.stage == Stage::Complete && report.touched);
    assert(report.polls == 1 && report.initialRead && report.syncRead);
    assert(report.initialRTC == 2 && report.finalRTC == 2);
    assert(report.initialControl == 0 && report.initialHost == 0);
    assert(ok.reset == 0 && ok.host == 0 && ok.forceWake == 3);
    assert(ok.delayedUs == kHoldUs && ok.writes == 5);
    assert(ok.offsets[0] == AR9002Reset::kRTCForceWake && ok.values[0] == 3);
    assert(ok.offsets[1] == AR9002Reset::kHostReset && ok.values[1] == 1);
    assert(ok.offsets[2] == AR9002Reset::kRTCResetControl && ok.values[2] == 1);
    assert(ok.offsets[3] == AR9002Reset::kRTCResetControl && ok.values[3] == 0);
    assert(ok.offsets[4] == AR9002Reset::kHostReset && ok.values[4] == 0);

    FakeBus sleeping;
    sleeping.rtc = 1;
    assert(run(makeBus(sleeping), report) == Result::NotAwake);
    assert(!report.touched && sleeping.writes == 0);

    FakeBus stuck;
    stuck.reset = 1;
    assert(run(makeBus(stuck), report) == Result::ResetAlreadyActive);
    assert(!report.touched);

    FakeBus ahb;
    ahb.host = 1;
    assert(run(makeBus(ahb), report) == Result::HostResetAlreadyActive);
    assert(!report.touched);

    FakeBus syncFault;
    syncFault.sync = kSyncFaults;
    assert(run(makeBus(syncFault), report) == Result::SyncTimeoutFault);
    assert(!report.touched && syncFault.writes == 0);

    FakeBus unreadable;
    unreadable.sync = 0xffffffffU;
    assert(run(makeBus(unreadable), report) == Result::ReadFailure);
    assert(!report.touched);

    FakeBus fails;
    fails.failWriteAt = 3;
    assert(run(makeBus(fails), report) == Result::WriteFailure);
    assert(report.touched && report.stage == Stage::AssertWarm);
    fails.failWriteAt = 0;
    assert(cleanup(makeBus(fails), report) == Result::CleanupComplete);
    assert(fails.host == 0 && fails.reset == 0);

    FakeBus timeout;
    timeout.stuckReset = true;
    assert(run(makeBus(timeout), report) == Result::ResetTimeout);
    assert(report.touched && report.polls == kTimeoutUs / kPollStepUs);
    assert(timeout.delayedUs == kTimeoutUs + kHoldUs);
    timeout.stuckReset = false;
    assert(cleanup(makeBus(timeout), report) == Result::CleanupComplete);

    FakeBus rtcLost;
    rtcLost.rtc = 0xffffffffU;
    assert(run(makeBus(rtcLost), report) == Result::ReadFailure);
    assert(rtcLost.writes == 0);

    Bus missing = makeBus(ok);
    missing.delayUs = nullptr;
    assert(run(missing, report) == Result::InvalidBus);
    assert(!report.touched);
}
