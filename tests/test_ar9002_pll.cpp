#include "../Ath9kMac/Hardware/Families/AR9002/AR9002PLL.hpp"

#include <assert.h>

namespace PLL = Ath9k::AR9002PLL;
namespace Reset = Ath9k::AR9002Reset;

struct FakePLL {
    uint32_t rtc = Reset::kRTCStatusOn;
    uint32_t reset = 0;
    uint32_t host = 0;
    uint32_t sync = 0;
    uint32_t pll = 0x11458;
    uint32_t clock = 0;
    uint32_t savedPLL = 0;
    uint32_t savedClock = 0;
    unsigned writes = 0;
    unsigned restorations = 0;
    unsigned delayUs = 0;
    bool armed = false;
    bool refuseArm = false;
    bool refusePLLWrite = false;
    bool refuseClockWrite = false;
    bool ignorePLLWrite = false;
    bool failClockRead = false;
};

static bool fakeRead(void *ctx, uint32_t offset, uint32_t *value)
{
    FakePLL &f = *static_cast<FakePLL *>(ctx);
    if (!value || !PLL::allowedRead(offset)) return false;
    if (offset == Reset::kRTCStatus) *value = f.rtc;
    else if (offset == Reset::kRTCResetControl) *value = f.reset;
    else if (offset == Reset::kHostReset) *value = f.host;
    else if (offset == Ath9k::AR9002WarmReset::kSyncCause) *value = f.sync;
    else if (offset == Reset::kRTCPLLControl) *value = f.pll;
    else if (offset == PLL::kRTCSleepClock) {
        if (f.failClockRead && f.writes) return false;
        *value = f.clock;
    } else return false;
    return true;
}

static bool fakeWrite(void *ctx, uint32_t offset, uint32_t value)
{
    FakePLL &f = *static_cast<FakePLL *>(ctx);
    if (!f.armed || !PLL::allowedWrite(offset, value)) return false;
    ++f.writes;
    if (offset == Reset::kRTCPLLControl) {
        if (f.refusePLLWrite) return false;
        if (!f.ignorePLLWrite) f.pll = value;
    } else if (offset == PLL::kRTCSleepClock) {
        if (f.refuseClockWrite) return false;
        f.clock = value;
    }
    return true;
}

static void fakeDelay(void *ctx, uint32_t delay)
{
    static_cast<FakePLL *>(ctx)->delayUs += delay;
}

static bool fakeArm(void *ctx, uint32_t pll, uint32_t clock)
{
    FakePLL &f = *static_cast<FakePLL *>(ctx);
    if (f.refuseArm || f.armed || f.pll != pll || f.clock != clock) return false;
    f.savedPLL = pll;
    f.savedClock = clock;
    f.armed = true;
    return true;
}

static bool fakeRestore(void *ctx, uint32_t offset, uint32_t value)
{
    FakePLL &f = *static_cast<FakePLL *>(ctx);
    if (!f.armed) return false;
    ++f.restorations;
    if (offset == Reset::kRTCPLLControl && value == f.savedPLL) f.pll = value;
    else if (offset == PLL::kRTCSleepClock && value == f.savedClock) f.clock = value;
    else return false;
    return true;
}

static PLL::Bus fakeBus(FakePLL &f)
{
    return {&f, fakeRead, fakeWrite, fakeDelay, fakeArm, fakeRestore};
}

int main()
{
    static_assert(Reset::kPll2G20 == 5164, "Linux ath9k 2G/20MHz PLL divider");
    static_assert(PLL::kSettleUs == 100, "Linux AR9002 PLL settle duration");
    static_assert(PLL::allowedWrite(Reset::kRTCPLLControl, 5164), "fixed divider");
    static_assert(PLL::allowedWrite(PLL::kRTCSleepClock, 2), "derived clock");
    static_assert(!PLL::allowedWrite(Reset::kRTCPLLControl, 70744), "no generic PLL writes");
    static_assert(!PLL::allowedWrite(0x9800, 0), "no PHY writes");
    static_assert(!PLL::allowedWrite(Reset::kRTCResetControl, 0), "no reset writes");

    PLL::Report report;
    FakePLL ok;
    assert(PLL::run(fakeBus(ok), report) == PLL::Result::Complete);
    assert(report.stage == PLL::Stage::Complete && report.pllWritten && report.derivedClockWritten);
    assert(report.originalRead && report.initialPLL == 70744 && report.initialClock == 0);
    assert(report.finalPLL == 5164 && report.finalClock == 2 && report.finalRTC == 2);
    assert(ok.pll == 5164 && ok.clock == 2 && ok.writes == 2);
    assert(ok.delayUs == 100 && !report.rollbackAttempted);

    FakePLL sleeping;
    sleeping.rtc = 0x31;
    assert(PLL::run(fakeBus(sleeping), report) == PLL::Result::RTCNotAwake);
    assert(!report.touched && sleeping.writes == 0);

    FakePLL resetActive;
    resetActive.reset = 1;
    assert(PLL::run(fakeBus(resetActive), report) == PLL::Result::ResetActive);
    assert(!report.touched);

    FakePLL hostActive;
    hostActive.host = 1;
    assert(PLL::run(fakeBus(hostActive), report) == PLL::Result::HostResetActive);
    assert(!report.touched);

    FakePLL syncFault;
    syncFault.sync = Ath9k::AR9002WarmReset::kSyncFaults;
    assert(PLL::run(fakeBus(syncFault), report) == PLL::Result::SyncTimeoutFault);
    assert(!report.touched);

    FakePLL badRead;
    badRead.pll = 0xffffffffU;
    assert(PLL::run(fakeBus(badRead), report) == PLL::Result::ReadFailure);
    assert(!report.touched);

    FakePLL armFails;
    armFails.refuseArm = true;
    assert(PLL::run(fakeBus(armFails), report) == PLL::Result::ArmRestoreFailure);
    assert(!report.touched && armFails.writes == 0);

    FakePLL firstWriteFails;
    firstWriteFails.refusePLLWrite = true;
    assert(PLL::run(fakeBus(firstWriteFails), report) == PLL::Result::WriteFailure);
    assert(report.rollbackAttempted && report.rollbackSucceeded);
    assert(firstWriteFails.pll == 70744 && firstWriteFails.clock == 0);

    FakePLL wrongReadback;
    wrongReadback.ignorePLLWrite = true;
    assert(PLL::run(fakeBus(wrongReadback), report) == PLL::Result::ReadbackMismatch);
    assert(report.rollbackAttempted && report.rollbackSucceeded);
    assert(wrongReadback.pll == 70744 && wrongReadback.clock == 0);

    FakePLL secondWriteFails;
    secondWriteFails.refuseClockWrite = true;
    assert(PLL::run(fakeBus(secondWriteFails), report) == PLL::Result::WriteFailure);
    assert(report.rollbackAttempted && report.rollbackSucceeded);
    assert(secondWriteFails.pll == 70744 && secondWriteFails.clock == 0);

    FakePLL clockUnreadable;
    clockUnreadable.failClockRead = true;
    assert(PLL::run(fakeBus(clockUnreadable), report) == PLL::Result::ReadFailure);
    assert(report.rollbackAttempted);
    assert(!report.rollbackSucceeded); // Simulated readback unavailable.

    PLL::Bus missing = fakeBus(ok);
    missing.armRestore = nullptr;
    assert(PLL::run(missing, report) == PLL::Result::InvalidBus);
}
