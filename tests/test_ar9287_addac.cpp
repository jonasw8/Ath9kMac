#include "../Ath9kMac/Hardware/Families/AR9002/AR9287ADDAC.hpp"
#include <assert.h>
#include <vector>
#include <utility>

namespace A = Ath9k::AR9287ADDAC;
namespace Reset = Ath9k::AR9002Reset;

struct Fake {
    uint32_t rtc = Reset::kRTCStatusOn;
    uint32_t reset = 0;
    uint32_t host = 0;
    uint32_t sync = 0;
    uint32_t pll = Reset::kPll2G20;
    uint32_t clock = Ath9k::AR9002PLL::kForceDerivedClock;
    uint32_t phy = 0xefb808ff;
    uint32_t selector = 0x52;
    uint32_t savedPHY = 0;
    uint32_t savedSelector = 0;
    int writeCalls = 0;
    int restoreCalls = 0;
    int failWriteAt = 0;
    int ignoreWriteAt = 0;
    int failReadAfterWriteAt = 0;
    bool failArm = false;
    bool failRestore = false;
    bool ignoreRestore = false;
    bool armed = false;
    std::vector<std::pair<uint32_t, uint32_t>> writes;
    std::vector<std::pair<uint32_t, uint32_t>> restores;
};

static bool read32(void *owner, uint32_t offset, uint32_t *out)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!out || !A::allowedRead(offset) ||
        (f.failReadAfterWriteAt && f.writeCalls >= f.failReadAfterWriteAt &&
         (offset == A::kPHYBase || offset == A::kADCSerialControl)))
        return false;
    if (offset == A::kPHYBase) *out = f.phy;
    else if (offset == A::kADCSerialControl) *out = f.selector;
    else if (offset == Reset::kRTCStatus) *out = f.rtc;
    else if (offset == Reset::kRTCResetControl) *out = f.reset;
    else if (offset == Reset::kHostReset) *out = f.host;
    else if (offset == Ath9k::AR9002WarmReset::kSyncCause) *out = f.sync;
    else if (offset == Reset::kRTCPLLControl) *out = f.pll;
    else if (offset == Ath9k::AR9002PLL::kRTCSleepClock) *out = f.clock;
    else return false;
    return true;
}

static bool arm(void *owner, uint32_t phy, uint32_t selector)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (f.failArm || f.armed || phy != f.phy || selector != f.selector)
        return false;
    f.savedPHY = phy;
    f.savedSelector = selector;
    f.armed = true;
    return true;
}

static bool write32(void *owner, uint32_t offset, uint32_t value)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!f.armed || !A::allowedWrite(offset, value)) return false;
    ++f.writeCalls;
    f.writes.push_back({offset, value});
    if (f.failWriteAt == f.writeCalls) return false;
    if (f.ignoreWriteAt != f.writeCalls) {
        if (offset == A::kPHYBase) f.phy = value;
        else f.selector = value;
    }
    return true;
}

static bool restore32(void *owner, uint32_t offset, uint32_t value)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!f.armed || !((offset == A::kPHYBase && value == f.savedPHY) ||
                       (offset == A::kADCSerialControl && value == f.savedSelector)))
        return false;
    ++f.restoreCalls;
    f.restores.push_back({offset, value});
    if (f.failRestore) return false;
    if (!f.ignoreRestore) {
        if (offset == A::kPHYBase) f.phy = value;
        else f.selector = value;
    }
    return true;
}

static A::Bus bus(Fake &f) { return {&f, read32, write32, arm, restore32}; }
static Ath9k::SiliconRevision chip() { return Ath9k::decodeSREV(1577727); }
static A::Result run(Fake &f, A::Report &r)
{
    return A::run(bus(f), chip(), 3, 3, 65536, true, r);
}

int main()
{
    static_assert(A::kPHYBase == 0x9800, "PHY base from ath9k");
    static_assert(A::kADCSerialControl == 0x9830, "AR_PHY_ADC_SERIAL_CTL");
    static_assert(A::allowedWrite(0x9800, 7), "PHY selector");
    static_assert(A::allowedWrite(0x9830, 1), "external ADDAC selector");
    static_assert(A::allowedWrite(0x9830, 0), "internal ADDAC selector");
    static_assert(!A::allowedWrite(0x9800, 0), "no arbitrary PHY writes");
    static_assert(!A::allowedWrite(0x9830, 2), "no arbitrary selector values");
    static_assert(!A::allowedWrite(0x9834, 1), "no arbitrary analog writes");
    static_assert(!A::allowedWrite(0x7800, 1), "no legacy ADDAC table");

    A::Report report;
    Fake ok;
    assert(run(ok, report) == A::Result::CompleteRestored);
    assert(report.stage == A::Stage::Complete && report.restored && report.writeAccepted);
    assert(report.phyReadback == 7 && report.externalReadback == 1 &&
           report.internalReadback == 0);
    assert(report.initialPHY == 0xefb808ff && report.initialSelector == 0x52);
    assert(report.restoredPHY == report.initialPHY &&
           report.restoredSelector == report.initialSelector);
    assert(ok.phy == 0xefb808ff && ok.selector == 0x52);
    assert(ok.writes.size() == 3 && ok.restores.size() == 2);
    assert(ok.writes[0] == std::make_pair(uint32_t(0x9800), uint32_t(7)));
    assert(ok.writes[1] == std::make_pair(uint32_t(0x9830), uint32_t(1)));
    assert(ok.writes[2] == std::make_pair(uint32_t(0x9830), uint32_t(0)));
    assert(ok.restores[0] == std::make_pair(uint32_t(0x9830), uint32_t(0x52)));
    assert(ok.restores[1] == std::make_pair(uint32_t(0x9800), uint32_t(0xefb808ff)));

    Fake missing;
    assert(A::run(bus(missing), chip(), 3, 3, 65536, false, report) ==
           A::Result::PrerequisitesMissing);
    assert(missing.writeCalls == 0);

    Fake wrongChip;
    assert(A::run(bus(wrongChip), Ath9k::decodeSREV(0), 3, 3,
                  65536, true, report) == A::Result::UnsupportedSilicon);
    assert(wrongChip.writeCalls == 0);

    Fake wrongMask;
    assert(A::run(bus(wrongMask), chip(), 4, 3, 65536, true, report) ==
           A::Result::InvalidChains);
    assert(wrongMask.writeCalls == 0);

    Fake shortBAR;
    assert(A::run(bus(shortBAR), chip(), 3, 3, 8192, true, report) ==
           A::Result::WindowTooSmall);
    assert(shortBAR.writeCalls == 0);

    Fake rtcOff;
    rtcOff.rtc = 0x31;
    assert(run(rtcOff, report) == A::Result::RTCNotAwake);
    assert(rtcOff.writeCalls == 0);

    Fake reset;
    reset.reset = 1;
    assert(run(reset, report) == A::Result::ResetActive && reset.writeCalls == 0);

    Fake host;
    host.host = 1;
    assert(run(host, report) == A::Result::HostResetActive && host.writeCalls == 0);

    Fake sync;
    sync.sync = Ath9k::AR9002WarmReset::kSyncFaults;
    assert(run(sync, report) == A::Result::SyncTimeoutFault && sync.writeCalls == 0);

    Fake pll;
    pll.pll = 70744;
    assert(run(pll, report) == A::Result::PLLNotReady && pll.writeCalls == 0);

    Fake clock;
    clock.clock = 0;
    assert(run(clock, report) == A::Result::PLLNotReady && clock.writeCalls == 0);

    Fake failArm;
    failArm.failArm = true;
    assert(run(failArm, report) == A::Result::ArmRestoreFailure && failArm.writeCalls == 0);

    for (int failAt = 1; failAt <= 3; ++failAt) {
        Fake failed;
        failed.failWriteAt = failAt;
        assert(run(failed, report) == A::Result::WriteFailure);
        assert(report.restored && failed.restoreCalls == 2);
        assert(failed.phy == 0xefb808ff && failed.selector == 0x52);
    }
    for (int ignoredAt = 1; ignoredAt <= 3; ++ignoredAt) {
        Fake ignored;
        ignored.ignoreWriteAt = ignoredAt;
        // If the original already equals the expected value for a stage,
        // an ignored write is indistinguishable from a successful write.
        assert(run(ignored, report) == A::Result::ReadbackMismatch);
        assert(report.restored && ignored.phy == 0xefb808ff && ignored.selector == 0x52);
    }

    Fake readFail;
    readFail.failReadAfterWriteAt = 2;
    assert(run(readFail, report) == A::Result::ReadFailure);
    assert(report.restoreAttempted && !report.restored);
    assert(readFail.restoreCalls == 2);

    Fake noRestore;
    noRestore.failRestore = true;
    assert(run(noRestore, report) == A::Result::RestoreFailure);
    assert(report.restoreAttempted && !report.restored);
    assert(noRestore.restoreCalls == 2);

    Fake ignoredRestore;
    ignoredRestore.ignoreRestore = true;
    assert(run(ignoredRestore, report) == A::Result::RestoreFailure);
    assert(!report.restored && ignoredRestore.phy == 7 && ignoredRestore.selector == 0);

    A::Bus missingRestore = bus(ok);
    missingRestore.restore32 = nullptr;
    assert(A::run(missingRestore, chip(), 3, 3, 65536, true, report) ==
           A::Result::InvalidBus);
}
