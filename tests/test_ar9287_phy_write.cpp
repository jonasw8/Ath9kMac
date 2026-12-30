#include "../Ath9kMac/Hardware/Families/AR9002/AR9287PHYWrite.hpp"
#include <assert.h>

namespace PHY = Ath9k::AR9287PHYWrite;
namespace Reset = Ath9k::AR9002Reset;

struct FakePHY {
    uint32_t rtc = Reset::kRTCStatusOn;
    uint32_t reset = 0;
    uint32_t host = 0;
    uint32_t sync = 0;
    uint32_t pll = Reset::kPll2G20;
    uint32_t clock = Ath9k::AR9002PLL::kForceDerivedClock;
    uint32_t phy = 0x00000088;
    uint32_t original = 0;
    uint32_t writes = 0;
    uint32_t restorations = 0;
    bool armed = false;
    bool failRead = false;
    bool failArm = false;
    bool failWrite = false;
    bool ignoreWrite = false;
    bool failRestore = false;
    bool ignoreRestore = false;
};

static bool fakeRead(void *owner, uint32_t offset, uint32_t *value)
{
    FakePHY &f = *static_cast<FakePHY *>(owner);
    if (!value || !PHY::allowedRead(offset) ||
        (offset == PHY::kPHYBase && f.failRead && f.writes))
        return false;
    if (offset == PHY::kPHYBase) *value = f.phy;
    else if (offset == Reset::kRTCStatus) *value = f.rtc;
    else if (offset == Reset::kRTCResetControl) *value = f.reset;
    else if (offset == Reset::kHostReset) *value = f.host;
    else if (offset == Ath9k::AR9002WarmReset::kSyncCause) *value = f.sync;
    else if (offset == Reset::kRTCPLLControl) *value = f.pll;
    else if (offset == Ath9k::AR9002PLL::kRTCSleepClock) *value = f.clock;
    else return false;
    return true;
}

static bool fakeArm(void *owner, uint32_t original)
{
    FakePHY &f = *static_cast<FakePHY *>(owner);
    if (f.failArm || f.armed || f.phy != original) return false;
    f.original = original;
    f.armed = true;
    return true;
}

static bool fakeWrite(void *owner, uint32_t offset, uint32_t value)
{
    FakePHY &f = *static_cast<FakePHY *>(owner);
    if (!f.armed || !PHY::allowedWrite(offset, value)) return false;
    ++f.writes;
    if (f.failWrite) return false;
    if (!f.ignoreWrite) f.phy = value;
    return true;
}

static bool fakeRestore(void *owner, uint32_t offset, uint32_t value)
{
    FakePHY &f = *static_cast<FakePHY *>(owner);
    if (!f.armed || offset != PHY::kPHYBase || value != f.original)
        return false;
    ++f.restorations;
    if (f.failRestore) return false;
    if (!f.ignoreRestore) f.phy = value;
    return true;
}

static PHY::Bus bus(FakePHY &f)
{
    return {&f, fakeRead, fakeWrite, fakeArm, fakeRestore};
}

static Ath9k::SiliconRevision ar9287()
{
    return Ath9k::decodeSREV(1577727);
}

static PHY::Result run(FakePHY &f, PHY::Report &report)
{
    return PHY::run(bus(f), ar9287(), 3, 3, 65536, true, report);
}

int main()
{
    static_assert(PHY::kPHYBase == 0x9800, "Linux AR_PHY(0) address");
    static_assert(PHY::allowedWrite(0x9800, 7), "only the first PHY-select write");
    static_assert(!PHY::allowedWrite(0x9800, 0), "no generic PHY write");
    static_assert(!PHY::allowedWrite(0x9838, 7), "no arbitrary PHY offsets");
    static_assert(!PHY::allowedWrite(0x7800, 7), "no analog shift-register writes");
    static_assert(!PHY::allowedWrite(0x7048, 2), "no PLL write in PHY phase");

    PHY::Report report;
    FakePHY ok;
    assert(run(ok, report) == PHY::Result::CompleteRestored);
    assert(report.stage == PHY::Stage::Complete);
    assert(report.snapshotValid && report.touched && report.restoreAttempted);
    assert(report.restored && report.initialValue == 0x88);
    assert(report.writtenReadback == 7 && report.restoredReadback == 0x88);
    assert(ok.phy == 0x88 && ok.writes == 1 && ok.restorations == 1);

    FakePHY noPrereqs;
    assert(PHY::run(bus(noPrereqs), ar9287(), 3, 3, 65536, false, report) ==
           PHY::Result::PrerequisitesMissing);
    assert(noPrereqs.writes == 0 && noPrereqs.restorations == 0);

    FakePHY wrongSilicon;
    assert(PHY::run(bus(wrongSilicon), Ath9k::decodeSREV(0),
                    3, 3, 65536, true, report) ==
           PHY::Result::UnsupportedSilicon);
    assert(wrongSilicon.writes == 0);

    FakePHY badMask;
    assert(PHY::run(bus(badMask), ar9287(), 4, 3, 65536, true, report) ==
           PHY::Result::InvalidChains);
    assert(badMask.writes == 0);

    FakePHY shortBAR;
    assert(PHY::run(bus(shortBAR), ar9287(), 3, 3, 8192, true, report) ==
           PHY::Result::WindowTooSmall);
    assert(shortBAR.writes == 0);

    FakePHY badRTC;
    badRTC.rtc = 0x31;
    assert(run(badRTC, report) == PHY::Result::RTCNotAwake);
    assert(badRTC.writes == 0);

    FakePHY badReset;
    badReset.reset = 1;
    assert(run(badReset, report) == PHY::Result::ResetActive);
    assert(badReset.writes == 0);

    FakePHY badHost;
    badHost.host = 1;
    assert(run(badHost, report) == PHY::Result::HostResetActive);
    assert(badHost.writes == 0);

    FakePHY badSync;
    badSync.sync = Ath9k::AR9002WarmReset::kSyncFaults;
    assert(run(badSync, report) == PHY::Result::SyncTimeoutFault);
    assert(badSync.writes == 0);

    FakePHY badPLL;
    badPLL.pll = 70744;
    assert(run(badPLL, report) == PHY::Result::PLLNotReady);
    assert(badPLL.writes == 0);

    FakePHY badClock;
    badClock.clock = 0;
    assert(run(badClock, report) == PHY::Result::PLLNotReady);
    assert(badClock.writes == 0);

    FakePHY refuseArm;
    refuseArm.failArm = true;
    assert(run(refuseArm, report) == PHY::Result::ArmRestoreFailure);
    assert(refuseArm.writes == 0);

    FakePHY refuseWrite;
    refuseWrite.failWrite = true;
    assert(run(refuseWrite, report) == PHY::Result::WriteFailure);
    assert(report.restored && refuseWrite.restorations == 1);
    assert(refuseWrite.phy == refuseWrite.original);

    FakePHY wrongReadback;
    wrongReadback.ignoreWrite = true;
    assert(run(wrongReadback, report) == PHY::Result::ReadbackMismatch);
    assert(report.restored && wrongReadback.phy == 0x88);

    FakePHY unreadableAfterWrite;
    unreadableAfterWrite.failRead = true;
    assert(run(unreadableAfterWrite, report) == PHY::Result::ReadFailure);
    assert(report.restoreAttempted && !report.restored);
    assert(unreadableAfterWrite.phy == 0x88);

    FakePHY refuseRestore;
    refuseRestore.failRestore = true;
    assert(run(refuseRestore, report) == PHY::Result::RestoreFailure);
    assert(!report.restored && refuseRestore.phy == 7);

    FakePHY ignoredRestore;
    ignoredRestore.ignoreRestore = true;
    assert(run(ignoredRestore, report) == PHY::Result::RestoreFailure);
    assert(!report.restored && ignoredRestore.phy == 7);

    PHY::Bus incomplete = bus(ok);
    incomplete.restore32 = nullptr;
    assert(PHY::run(incomplete, ar9287(), 3, 3, 65536, true, report) ==
           PHY::Result::InvalidBus);
}
