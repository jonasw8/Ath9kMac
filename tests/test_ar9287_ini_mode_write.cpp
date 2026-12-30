#include "../Ath9kMac/Hardware/Families/AR9002/AR9287INIModeWrite.hpp"
#include <assert.h>
#include <vector>
#include <utility>

namespace I = Ath9k::AR9287INIModeWrite;
namespace R = Ath9k::AR9002Reset;

struct Fake {
    uint32_t rtc = R::kRTCStatusOn;
    uint32_t reset = 0;
    uint32_t host = 0;
    uint32_t sync = 0;
    uint32_t pll = R::kPll2G20;
    uint32_t clock = Ath9k::AR9002PLL::kForceDerivedClock;
    uint32_t registers[I::kSampleCount] = {0x88, 0x77, 0x66, 0x55, 0x44,
                                           0x33, 0x22, 0x11, 0x99};
    uint32_t saved[I::kSampleCount] = {};
    size_t writeCalls = 0;
    size_t restoreCalls = 0;
    size_t failWriteAt = 0;
    size_t ignoreWriteAt = 0;
    size_t failReadAfterWrite = 0;
    bool failArm = false;
    bool failRestore = false;
    bool ignoreRestore = false;
    bool armed = false;
    std::vector<std::pair<uint32_t, uint32_t>> writes;
    std::vector<std::pair<uint32_t, uint32_t>> restores;
};

static size_t findIndex(uint32_t offset)
{
    for (size_t i = 0; i < I::kSampleCount; ++i) {
        if (I::kSamples[i].registerOffset == offset)
            return i;
    }
    return I::kSampleCount;
}

static bool read32(void *owner, uint32_t offset, uint32_t *out)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!out || !I::allowedRead(offset)) return false;
    const size_t i = findIndex(offset);
    if (i != I::kSampleCount) {
        if (f.failReadAfterWrite && f.writeCalls >= f.failReadAfterWrite)
            return false;
        *out = f.registers[i];
    } else if (offset == R::kRTCStatus) *out = f.rtc;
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
    if (f.failArm || f.armed || !values ||
        (count != I::kBasicSampleCount && count != I::kExtendedSampleCount &&
         count != I::kIncrementalSampleCount))
        return false;
    for (size_t i = 0; i < count; ++i) {
        if (values[i] != f.registers[i]) return false;
    }
    for (size_t i = 0; i < count; ++i) f.saved[i] = values[i];
    f.armed = true;
    return true;
}

static bool write32(void *owner, uint32_t offset, uint32_t value)
{
    Fake &f = *static_cast<Fake *>(owner);
    if (!f.armed || !I::allowedWrite(offset, value)) return false;
    ++f.writeCalls;
    f.writes.push_back({offset, value});
    if (f.failWriteAt == f.writeCalls) return false;
    if (f.ignoreWriteAt != f.writeCalls)
        f.registers[findIndex(offset)] = value;
    return true;
}

static bool restore32(void *owner, uint32_t offset, uint32_t value)
{
    Fake &f = *static_cast<Fake *>(owner);
    const size_t i = findIndex(offset);
    if (!f.armed || i == I::kSampleCount || value != f.saved[i])
        return false;
    ++f.restoreCalls;
    f.restores.push_back({offset, value});
    if (f.failRestore) return false;
    if (!f.ignoreRestore) f.registers[i] = value;
    return true;
}

static I::Bus bus(Fake &f) { return {&f, read32, write32, arm, restore32}; }
static Ath9k::SiliconRevision chip() { return Ath9k::decodeSREV(1577727); }
static I::Result run(Fake &f, I::Report &r)
{
    return I::run(bus(f), chip(), 3, 3, 65536, true, r);
}

static void confirmRestore(const Fake &f)
{
    assert(f.registers[0] == 0x88 && f.registers[1] == 0x77 &&
           f.registers[2] == 0x66 && f.registers[3] == 0x55 &&
           f.registers[4] == 0x44 && f.registers[5] == 0x33 &&
           f.registers[6] == 0x22 && f.registers[7] == 0x11 &&
           f.registers[8] == 0x99);
}

int main()
{
    static_assert(I::kBasicSampleCount == 3, "Basic test unchanged");
    static_assert(I::kExtendedSampleCount == 6, "Six HT20 registers in extended test");
    static_assert(I::kIncrementalSampleCount == 9, "Nine HT20 registers in incremental test");
    static_assert(I::allowedWrite(0x9804, 0x300), "first sample");
    static_assert(I::allowedWrite(0x9820, 0x02020200), "second sample");
    static_assert(I::allowedWrite(0x9824, 0x01000e0e), "third sample");
    static_assert(!I::allowedWrite(0x9804, 7), "never an arbitrary mode value");
    static_assert(!I::allowedWrite(0x9800, 7), "no PHY-select write here");
    static_assert(!I::allowedWrite(0x9830, 1), "no ADDAC transition here");
    static_assert(!I::allowedWrite(0x7800, 0), "no analog writes");
    static_assert(!I::allowedWrite(0x8014, 0x08400b00), "no MAC timing writes");

    I::Report r;
    Fake ok;
    assert(run(ok, r) == I::Result::CompleteRestored);
    assert(r.stage == I::Stage::Complete && r.restored && r.touched);
    assert(r.snapshotValid && r.snapshotCount == 3 && r.writtenCount == 3 &&
           r.verifiedCount == 3);
    assert(ok.writes.size() == 3 && ok.restores.size() == 3);
    for (size_t i = 0; i < I::kBasicSampleCount; ++i) {
        assert(ok.writes[i] == std::make_pair(I::kSamples[i].registerOffset,
                                              I::kSamples[i].ht20Value));
        assert(ok.restores[i].first == I::kSamples[I::kBasicSampleCount - 1 - i].registerOffset);
        assert(r.initial[i] == r.restoredReadback[i]);
        assert(r.programmed[i] == I::kSamples[i].ht20Value);
    }
    confirmRestore(ok);

    Fake prereq;
    assert(I::run(bus(prereq), chip(), 3, 3, 65536, false, r) ==
           I::Result::PrerequisitesMissing && prereq.writeCalls == 0);
    Fake wrongSilicon;
    assert(I::run(bus(wrongSilicon), Ath9k::decodeSREV(0), 3, 3, 65536,
                  true, r) == I::Result::UnsupportedSilicon);
    Fake wrongChains;
    assert(I::run(bus(wrongChains), chip(), 0, 3, 65536, true, r) ==
           I::Result::InvalidChains);
    Fake smallBAR;
    assert(I::run(bus(smallBAR), chip(), 3, 3, 2048, true, r) ==
           I::Result::WindowTooSmall);

    Fake rtcOff;
    rtcOff.rtc = 0x31;
    assert(run(rtcOff, r) == I::Result::RTCNotAwake);
    Fake reset;
    reset.reset = 1;
    assert(run(reset, r) == I::Result::ResetActive);
    Fake host;
    host.host = 1;
    assert(run(host, r) == I::Result::HostResetActive);
    Fake sync;
    sync.sync = Ath9k::AR9002WarmReset::kSyncFaults;
    assert(run(sync, r) == I::Result::SyncTimeoutFault);
    Fake pll;
    pll.pll = 0;
    assert(run(pll, r) == I::Result::PLLNotReady);
    Fake clock;
    clock.clock = 0;
    assert(run(clock, r) == I::Result::PLLNotReady);
    assert(r.writtenCount == 0);

    Fake armFail;
    armFail.failArm = true;
    assert(run(armFail, r) == I::Result::ArmRestoreFailure && armFail.writeCalls == 0);

    for (size_t failIndex = 1; failIndex <= I::kBasicSampleCount; ++failIndex) {
        Fake failed;
        failed.failWriteAt = failIndex;
        assert(run(failed, r) == I::Result::WriteFailure);
        assert(r.restoreAttempted && r.restored && failed.restoreCalls == 3);
        confirmRestore(failed);
    }
    for (size_t ignoredIndex = 1; ignoredIndex <= I::kBasicSampleCount; ++ignoredIndex) {
        Fake ignored;
        ignored.ignoreWriteAt = ignoredIndex;
        assert(run(ignored, r) == I::Result::ReadbackMismatch);
        assert(r.restored);
        confirmRestore(ignored);
    }

    Fake readFailure;
    readFailure.failReadAfterWrite = 2;
    assert(run(readFailure, r) == I::Result::ReadFailure);
    assert(r.restoreAttempted && !r.restored && readFailure.restoreCalls == 3);

    Fake restoreFailure;
    restoreFailure.failRestore = true;
    assert(run(restoreFailure, r) == I::Result::RestoreFailure);
    assert(!r.restored && restoreFailure.restoreCalls == 3);

    Fake ignoredRestore;
    ignoredRestore.ignoreRestore = true;
    assert(run(ignoredRestore, r) == I::Result::RestoreFailure);
    assert(!r.restored && ignoredRestore.registers[0] == I::kSamples[0].ht20Value);

    I::Bus missingBus = bus(ok);
    missingBus.restore32 = nullptr;
    assert(I::run(missingBus, chip(), 3, 3, 65536, true, r) == I::Result::InvalidBus);

    Fake extended;
    assert(I::run(bus(extended), chip(), 3, 3, 65536, true, r,
                  I::kExtendedSampleCount) == I::Result::CompleteRestored);
    assert(r.sampleCount == 6 && r.snapshotCount == 6 && r.writtenCount == 6 &&
           r.verifiedCount == 6 && r.restored);
    assert(extended.writes.size() == 6 && extended.restores.size() == 6);
    for (size_t i = 0; i < I::kExtendedSampleCount; ++i) {
        assert(extended.writes[i] == std::make_pair(I::kSamples[i].registerOffset,
                                                    I::kSamples[i].ht20Value));
        assert(extended.restores[i].first ==
               I::kSamples[I::kExtendedSampleCount - 1 - i].registerOffset);
        assert(r.initial[i] == r.restoredReadback[i]);
    }
    confirmRestore(extended);

    Fake incremental;
    assert(I::run(bus(incremental), chip(), 3, 3, 65536, true, r,
                  I::kIncrementalSampleCount) == I::Result::CompleteRestored);
    assert(r.sampleCount == 9 && r.snapshotCount == 9 &&
           r.writtenCount == 9 && r.verifiedCount == 9 && r.restored);
    assert(incremental.writes.size() == 9 && incremental.restores.size() == 9);
    for (size_t i = 0; i < I::kIncrementalSampleCount; ++i) {
        assert(incremental.writes[i] == std::make_pair(I::kSamples[i].registerOffset,
                                                       I::kSamples[i].ht20Value));
        assert(incremental.restores[i].first ==
               I::kSamples[I::kIncrementalSampleCount - 1 - i].registerOffset);
        assert(r.initial[i] == r.restoredReadback[i]);
    }
    confirmRestore(incremental);

    for (size_t failIndex = 7; failIndex <= I::kIncrementalSampleCount; ++failIndex) {
        Fake failedIncremental;
        failedIncremental.failWriteAt = failIndex;
        assert(I::run(bus(failedIncremental), chip(), 3, 3, 65536, true, r,
                      I::kIncrementalSampleCount) == I::Result::WriteFailure);
        assert(r.restored && failedIncremental.restoreCalls == 9);
        confirmRestore(failedIncremental);
    }

    for (size_t failIndex = 4; failIndex <= I::kExtendedSampleCount; ++failIndex) {
        Fake failedExtended;
        failedExtended.failWriteAt = failIndex;
        assert(I::run(bus(failedExtended), chip(), 3, 3, 65536, true, r,
                      I::kExtendedSampleCount) == I::Result::WriteFailure);
        assert(r.restored && failedExtended.restoreCalls == 6);
        confirmRestore(failedExtended);
    }

    Fake invalidCount;
    assert(I::run(bus(invalidCount), chip(), 3, 3, 65536, true, r, 2) ==
           I::Result::InvalidSampleCount);
    assert(invalidCount.writeCalls == 0);
}
