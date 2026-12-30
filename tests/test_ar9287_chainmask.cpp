#include "../Ath9kMac/Hardware/Families/AR9002/AR9287ChainmaskTest.hpp"
#include <assert.h>
#include <vector>

namespace C = Ath9k::AR9287ChainmaskTest;
namespace R = Ath9k::AR9002Reset;

struct Fake {
    uint32_t regs[C::kRegisterCount] = {1, 1, 1};
    uint32_t saved[C::kRegisterCount] = {};
    uint32_t rtc = R::kRTCStatusOn;
    uint32_t reset = 0, host = 0, sync = 0;
    uint32_t pll = R::kPll2G20;
    uint32_t clock = Ath9k::AR9002PLL::kForceDerivedClock;
    uint32_t active = 0;
    size_t writes = 0, restores = 0;
    size_t failWrite = 0, ignoreWrite = 0, failReadAfter = 0;
    bool armed = false, failArm = false, failRestore = false, ignoreRestore = false;
    std::vector<uint32_t> writeOffsets, restoreOffsets;
};

static size_t slot(uint32_t offset)
{
    for (size_t i = 0; i < C::kRegisterCount; ++i)
        if (C::kOffsets[i] == offset) return i;
    return C::kRegisterCount;
}
static bool read32(void *owner, uint32_t offset, uint32_t *out)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!out || !C::allowedRead(offset)) return false;
    const size_t i = slot(offset);
    if (i != C::kRegisterCount) {
        if (f.failReadAfter && f.writes >= f.failReadAfter) return false;
        *out = f.regs[i];
    } else if (offset == C::kPHYActive) *out = f.active;
    else if (offset == R::kRTCStatus) *out = f.rtc;
    else if (offset == R::kRTCResetControl) *out = f.reset;
    else if (offset == R::kHostReset) *out = f.host;
    else if (offset == Ath9k::AR9002WarmReset::kSyncCause) *out = f.sync;
    else if (offset == R::kRTCPLLControl) *out = f.pll;
    else if (offset == Ath9k::AR9002PLL::kRTCSleepClock) *out = f.clock;
    else return false;
    return true;
}
static bool arm(void *owner, const uint32_t *values, size_t count)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (f.armed || f.failArm || !values || count != C::kRegisterCount || f.active)
        return false;
    for (size_t i = 0; i < count; ++i)
        if (values[i] != f.regs[i]) return false;
    for (size_t i = 0; i < count; ++i) f.saved[i] = values[i];
    f.armed = true;
    return true;
}
static bool write32(void *owner, uint32_t offset, uint32_t value)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!f.armed || f.active || !C::allowedWrite(offset, value)) return false;
    ++f.writes;
    f.writeOffsets.push_back(offset);
    if (f.failWrite == f.writes) return false;
    if (f.ignoreWrite != f.writes) f.regs[slot(offset)] = value;
    return true;
}
static bool restore32(void *owner, uint32_t offset, uint32_t value)
{
    Fake &f = *static_cast<Fake *>(owner);
    const size_t index = slot(offset);
    if (!f.armed || index == C::kRegisterCount || value != f.saved[index]) return false;
    ++f.restores;
    f.restoreOffsets.push_back(offset);
    if (f.failRestore) return false;
    if (!f.ignoreRestore) f.regs[index] = value;
    return true;
}
static C::Bus bus(Fake &f) { return {&f, read32, write32, arm, restore32}; }
static Ath9k::SiliconRevision chip() { return Ath9k::decodeSREV(1577727); }
static C::Result run(Fake &f, C::Report &r)
{
    return C::run(bus(f), chip(), 3, 3, 65536, true, r);
}
static void original(const Fake &f)
{
    for (size_t i = 0; i < C::kRegisterCount; ++i) assert(f.regs[i] == 1);
}

int main()
{
    static_assert(C::kRegisterCount == 3, "only three registers");
    static_assert(C::allowedWrite(0x99a4, 3), "RX");
    static_assert(C::allowedWrite(0xa39c, 3), "CAL");
    static_assert(C::allowedWrite(0x832c, 3), "TX selfgen");
    static_assert(!C::allowedWrite(0x99a4, 7), "arbitrary mask blocked");
    static_assert(!C::allowedWrite(0x9874, 3), "synth write blocked");
    static_assert(!C::allowedWrite(0x981c, 1), "PHY activation blocked");
    static_assert(!C::allowedWrite(0x7800, 3), "analog write blocked");

    C::Report r;
    Fake good;
    assert(run(good, r) == C::Result::CompleteRestored);
    assert(r.stage == C::Stage::Complete && r.snapshotCount == 3 &&
           r.writtenCount == 3 && r.verifiedCount == 3);
    assert(r.touched && r.restored && r.restoreAttempted);
    for (size_t i = 0; i < C::kRegisterCount; ++i) {
        assert(good.writeOffsets[i] == C::kOffsets[i]);
        assert(good.restoreOffsets[i] == C::kOffsets[C::kRegisterCount - 1 - i]);
        assert(r.programmed[i] == 3 && r.restoredReadback[i] == 1);
    }
    original(good);

    Fake prereq;
    assert(C::run(bus(prereq), chip(), 3, 3, 65536, false, r) ==
           C::Result::PrerequisitesMissing && prereq.writes == 0);
    Fake wrongChip;
    assert(C::run(bus(wrongChip), Ath9k::decodeSREV(0), 3, 3, 65536,
                  true, r) == C::Result::UnsupportedSilicon);
    Fake wrongTX;
    assert(C::run(bus(wrongTX), chip(), 1, 3, 65536, true, r) ==
           C::Result::UnsupportedMask);
    Fake wrongRX;
    assert(C::run(bus(wrongRX), chip(), 3, 1, 65536, true, r) ==
           C::Result::UnsupportedMask);
    Fake smallBAR;
    assert(C::run(bus(smallBAR), chip(), 3, 3, 1024, true, r) ==
           C::Result::WindowTooSmall);
    Fake rtcOff; rtcOff.rtc = 0x31;
    assert(run(rtcOff, r) == C::Result::RTCNotAwake);
    Fake reset; reset.reset = 1;
    assert(run(reset, r) == C::Result::ResetActive);
    Fake host; host.host = 1;
    assert(run(host, r) == C::Result::HostResetActive);
    Fake sync; sync.sync = Ath9k::AR9002WarmReset::kSyncFaults;
    assert(run(sync, r) == C::Result::SyncTimeoutFault);
    Fake badPLL; badPLL.pll = 0;
    assert(run(badPLL, r) == C::Result::PLLNotReady);
    Fake badClock; badClock.clock = 0;
    assert(run(badClock, r) == C::Result::PLLNotReady);
    Fake active; active.active = 1;
    assert(run(active, r) == C::Result::PHYActive && active.writes == 0);
    Fake failArm; failArm.failArm = true;
    assert(run(failArm, r) == C::Result::ArmRestoreFailure && failArm.writes == 0);

    for (size_t n = 1; n <= C::kRegisterCount; ++n) {
        Fake failed; failed.failWrite = n;
        assert(run(failed, r) == C::Result::WriteFailure);
        assert(r.restored && failed.restores == 3); original(failed);
        Fake ignored; ignored.ignoreWrite = n;
        assert(run(ignored, r) == C::Result::ReadbackMismatch);
        assert(r.restored && ignored.restores == 3); original(ignored);
    }
    Fake readFailed; readFailed.failReadAfter = 2;
    assert(run(readFailed, r) == C::Result::ReadFailure);
    assert(r.restoreAttempted && !r.restored && readFailed.restores == 3);
    Fake restoreFailed; restoreFailed.failRestore = true;
    assert(run(restoreFailed, r) == C::Result::RestoreFailure);
    assert(!r.restored && restoreFailed.restores == 3);
    Fake ignoredRestore; ignoredRestore.ignoreRestore = true;
    assert(run(ignoredRestore, r) == C::Result::RestoreFailure);
    assert(!r.restored && ignoredRestore.regs[0] == 3);
    C::Bus invalid = bus(good); invalid.armRestore = nullptr;
    assert(C::run(invalid, chip(), 3, 3, 65536, true, r) == C::Result::InvalidBus);
    return 0;
}
