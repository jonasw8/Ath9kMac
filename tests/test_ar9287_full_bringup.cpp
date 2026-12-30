#define ATH9K_HOST_TEST_PERMISSIVE_ROLLBACK 1
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287FullBringup.hpp"
#include "../Ath9kMac/Hardware/Ath9kHAL.hpp"
#include <assert.h>
#include <map>
#include <stdio.h>

namespace F = Ath9k::AR9287FullBringup;
namespace I = Ath9k::AR9287INIBulkPlan;
namespace R = Ath9k::AR9002Reset;

struct Fake {
    std::map<uint32_t, uint32_t> registers;
    std::map<uint32_t, uint32_t> initial;
    size_t armed = 0;
    size_t writeCount = 0;
    size_t restoreCount = 0;
    size_t failWriteAt = 0;
    size_t ignoreWriteAt = 0;
    size_t failRestoreAt = 0;
    size_t ignoreRestoreAt = 0;
    size_t delays = 0;
    size_t transientReadAtWrite = 0;
    uint32_t lastWriteOffset = 0;
    bool transientReadInjected = false;
    bool preserveCCAMinPower = false;
    uint32_t corruptCCAWritableBits = 0;
    bool zeroC968Readback = false;
    bool zeroC968UntilPHYActive = false;
    bool c968UnverifiableAfterWrite = false;
    bool c968Written = false;
    bool ignoreFirstModeWrites = false;
    bool zeroRXGainReadback = false;
    bool dynamic99BCReadback = false;
    bool wrote99BC = false;
    bool sawPHYOn = false;
    bool sawPHYOffAfterOn = false;
    uint32_t lastDelayUs = 0;

    Fake()
    {
        for (size_t i = 0; i < I::kTotalCount; ++i) {
            const auto row = I::at(i);
            registers.emplace(row.offset, 0x12300000U ^ row.offset);
        }
        registers[F::kPHYSelect] = 0x22;
        registers[F::kADCSerial] = 0;
        registers[Ath9k::AR9287ChannelPlan::kSynthControl] = 0;
        registers[R::kRTCStatus] = R::kRTCStatusOn;
        registers[R::kRTCResetControl] = 0;
        registers[R::kHostReset] = 0;
        registers[Ath9k::AR9002WarmReset::kSyncCause] = 0;
        registers[R::kRTCPLLControl] = R::kPll2G20;
        registers[Ath9k::AR9002PLL::kRTCSleepClock] =
            Ath9k::AR9002PLL::kForceDerivedClock;
        registers[Ath9k::AR9287ChannelPlan::kPHYActive] = 0;
        registers[F::kPHYRXDelay] = 0x3e8U;
        initial = registers;
    }
};

static bool read32(void *owner, uint32_t offset, uint32_t *value)
{
    auto &f = *static_cast<Fake *>(owner);
    auto i = f.registers.find(offset);
    if (!value || i == f.registers.end()) return false;
    *value = i->second;
    if (f.zeroC968Readback && offset == F::kC968ModeRegister)
        *value = 0;
    if (f.zeroC968UntilPHYActive && offset == F::kC968ModeRegister &&
        f.registers[Ath9k::AR9287ChannelPlan::kPHYActive] == 0)
        *value = 0;
    if (f.c968UnverifiableAfterWrite && f.c968Written &&
        offset == F::kC968ModeRegister)
        *value = 0;
    if (f.dynamic99BCReadback && f.wrote99BC && offset == 0x99bcU)
        *value |= 0x019f0000U;
    if (f.zeroRXGainReadback) {
        for (size_t index = I::kModeCount;
             index < I::kModeCount + I::kRXGainCount; ++index) {
            if (I::at(index).offset == offset) {
                *value = 0;
                break;
            }
        }
    }
    if (f.transientReadAtWrite != 0 &&
        f.writeCount == f.transientReadAtWrite &&
        !f.transientReadInjected && offset == f.lastWriteOffset) {
        *value ^= 1U;
        f.transientReadInjected = true;
    }
    return true;
}

static bool arm(void *owner, size_t count)
{
    auto &f = *static_cast<Fake *>(owner);
    if (count != f.armed + 1 || count > F::kJournalCapacity) return false;
    f.armed = count;
    return true;
}

static bool write32(void *owner, uint32_t offset, uint32_t value)
{
    auto &f = *static_cast<Fake *>(owner);
    ++f.writeCount;
    f.lastWriteOffset = offset;
    if (offset == Ath9k::AR9287ChannelPlan::kPHYActive && value == 1)
        f.sawPHYOn = true;
    if (offset == F::kC968ModeRegister) f.c968Written = true;
    if (offset == 0x99bcU) f.wrote99BC = true;
    if (f.writeCount != f.ignoreWriteAt &&
        !(f.ignoreFirstModeWrites && f.writeCount >= 4 && f.writeCount <= 16)) {
        if (f.preserveCCAMinPower && offset == F::kCCAModeRegister)
            value = (value & ~F::kCCAMinPowerFieldMask) |
                    (f.registers[offset] & F::kCCAMinPowerFieldMask);
        if (offset == F::kCCAModeRegister)
            value ^= f.corruptCCAWritableBits;
        f.registers[offset] = value;
    }
    // Model failure after MMIO has already reached the device.
    return f.writeCount != f.failWriteAt;
}

static bool restore32(void *owner, uint32_t offset, uint32_t value)
{
    auto &f = *static_cast<Fake *>(owner);
    ++f.restoreCount;
    if (offset == Ath9k::AR9287ChannelPlan::kPHYActive && value == 0 &&
        f.sawPHYOn)
        f.sawPHYOffAfterOn = true;
    if (f.restoreCount == f.failRestoreAt) return false;
    if (f.restoreCount == f.ignoreRestoreAt) return true;
    if (f.preserveCCAMinPower && offset == F::kCCAModeRegister)
        value = (value & ~F::kCCAMinPowerFieldMask) |
                (f.registers[offset] & F::kCCAMinPowerFieldMask);
    f.registers[offset] = value;
    return true;
}

static void delay(void *owner, uint32_t us)
{
    auto &f = *static_cast<Fake *>(owner);
    ++f.delays;
    f.lastDelayUs = us;
}

static F::Bus bus(Fake &fake)
{
    return {&fake, read32, arm, write32, restore32, delay};
}

static F::Result run(Fake &fake, F::JournalEntry *journal,
                     F::Report &report, bool prereq = true,
                     bool busMaster = false, uint8_t mask = 3,
                     bool survey = false, bool phyProbe = false)
{
    return Ath9k::Ath9kHAL::surveyAR9287(bus(fake), Ath9k::decodeSREV(1577727), mask, 3,
                  65536, prereq, busMaster, journal, F::kJournalCapacity, report,
                  survey, phyProbe);
}

int main()
{
    static_assert(F::kJournalCapacity == 722, "INI+PHY+ADDAC+2x2+synth+PHY pulse");
    static_assert(F::phyProbeDelayUs(0) == 100, "base activation delay");
    static_assert(F::phyProbeDelayUs(0x3fff) == 1738, "bounded HT20 synth wait");
    static_assert(F::safeTable(), "INI table must not activate PHY");
    static_assert(!F::allowedTableRow(0x981c, 1), "PHY enable prohibited");
    static_assert(F::allowedTableRow(0x981c, 0), "PHY off permitted");
    static_assert(!F::allowedTableRow(0x9874, 9), "unsolicited synth forbidden");
    static_assert(F::writeReadbackMask(F::kCCAModeRegister, F::kCCAModeINIValue) ==
                  ~F::kCCAMinPowerFieldMask, "CCA measurement field must be masked");
    static_assert(F::writeReadbackMask(F::kCCAModeRegister, 0x0001ce01U) ==
                  0xffffffffU, "unrecognized CCA writes must verify all 32 bits");
    static_assert(F::writeReadbackMask(0x9868U, F::kCCAModeINIValue) ==
                  0xffffffffU, "neighboring registers must verify all 32 bits");
    static_assert(F::iniReadbackPolicy(F::kCCAModeRegister, F::kCCAModeINIValue, false) ==
                  F::ReadbackPolicy::MaskedCCA, "CCA-only mask policy");
    static_assert(F::iniReadbackPolicy(F::kC968ModeRegister, F::kC968ModeINIValue, false) ==
                  F::ReadbackPolicy::DiagnosticC968, "C968 diagnostics, not bypass");
    static_assert(F::iniReadbackPolicy(F::kC968ModeRegister, 0x000003cf, false) ==
                  F::ReadbackPolicy::Exact, "unrecognized C968 value remains strict");
    static_assert(F::iniReadbackPolicy(F::kC968ModeRegister - 4, F::kC968ModeINIValue, false) ==
                  F::ReadbackPolicy::Exact, "no blanket MMIO exemption");
    static_assert(F::iniReadbackPolicy(0x7800, 0, true) ==
                  F::ReadbackPolicy::UnverifiedAnalog, "old analog policy remains");
    static_assert(F::kSurveyMaxMismatches == 8, "survey remains bounded");
    static_assert(!Ath9k::Ath9kHAL::passiveRXReadiness().ready(),
                  "register survey must never claim passive RX");
    static_assert(F::surveyEligible(F::kC968ModeRegister, F::kC968ModeINIValue,
                  F::ReadbackPolicy::DiagnosticC968), "only known INI data");
    static_assert(!F::surveyEligible(F::kCCAModeRegister, F::kCCAModeINIValue,
                  F::ReadbackPolicy::MaskedCCA), "CCA writable-bit failures remain fatal");
    static_assert(!F::surveyEligible(Ath9k::AR9287ChannelPlan::kPHYActive, 0,
                  F::ReadbackPolicy::Exact), "survey cannot bypass PHY_ACTIVE");
    static_assert(!F::surveyEligible(Ath9k::AR9287ChainmaskTest::kRXMask, 1,
                  F::ReadbackPolicy::Exact), "survey cannot bypass chainmask");

    F::JournalEntry journal[F::kJournalCapacity] = {};
    F::Report report;
    Fake good;
    const auto goodResult = run(good, journal, report);
    if (goodResult != F::Result::Complete)
        fprintf(stderr, "FullBringup failed: %s at %s, armed=%zu, ini=%zu\n",
                F::resultName(goodResult), F::stageName(report.stage),
                report.armed, report.iniWritten);
    assert(goodResult == F::Result::Complete);
    assert(report.stage == F::Stage::Complete);
    assert(report.armed == 721 && report.iniWritten == 714 &&
           report.chainWritten == 3 && report.synthesizerWritten);
    assert(good.registers[Ath9k::AR9287ChannelPlan::kPHYActive] == 0);
    for (auto offset : Ath9k::AR9287ChainmaskTest::kOffsets)
        assert(good.registers[offset] == 3);
    assert(good.registers[Ath9k::AR9287ChannelPlan::kSynthControl] ==
           Ath9k::AR9287ChannelPlan::synthLow30(2412));
    // Safe kernel policy must refuse to replay opaque gain/analog snapshots.
    F::Report safeReport = report;
    const size_t restoreBefore = good.restoreCount;
    assert(!F::restore(bus(good), journal, safeReport));
    assert(safeReport.rollbackUnsafeSnapshotsSkipped > 0);
    assert(safeReport.rollbackFailureCount >= safeReport.rollbackUnsafeSnapshotsSkipped);
    assert(good.restoreCount - restoreBefore < safeReport.armed);
    assert(safeReport.rollbackFailureCaptured);
    assert(!safeReport.restoreVerified);
    // Regression: two writes to the same register, later opaque snapshot.
    // Never replay an earlier seemingly trustworthy value for that address.
    F::JournalEntry repeated[2] = {};
    repeated[0].offset = F::kPHYSelect;
    repeated[0].previous = 0x22;
    repeated[0].snapshotTrusted = true;
    repeated[1].offset = F::kPHYSelect;
    repeated[1].previous = 0x77;
    repeated[1].snapshotTrusted = false;
    F::Report repeatedReport;
    repeatedReport.armed = 2;
    Fake repeatedFake;
    const size_t repeatedRestoreBefore = repeatedFake.restoreCount;
    assert(!F::restore(bus(repeatedFake), repeated, repeatedReport));
    assert(repeatedReport.rollbackUnsafeSnapshotsSkipped == 2);
    assert(repeatedFake.restoreCount == repeatedRestoreBefore);

    assert(F::restorePermissiveSimulationOnly(bus(good), journal, report));
    assert(report.restored == 721 && good.registers == good.initial);

    Fake failed;
    failed.failWriteAt = 7;
    assert(run(failed, journal, report) == F::Result::WriteFailure);
    assert(report.armed == 7 && report.iniWritten == 3);
    assert(F::restorePermissiveSimulationOnly(bus(failed), journal, report));
    assert(failed.registers == failed.initial);

    Fake mismatch;
    mismatch.ignoreWriteAt = 4;
    assert(run(mismatch, journal, report) == F::Result::VerifyFailure);
    assert(report.failureCaptured && report.failureINIIndex == 0);
    assert(report.failureOffset == 0x1030U &&
           report.failureExpected == I::at(0).value);
    assert(report.failurePreviousValid && report.failureImmediateValid &&
           report.failureDelayedValid);
    assert(report.failurePrevious == mismatch.initial[0x1030U]);
    assert(report.failureImmediate == mismatch.initial[0x1030U] &&
           report.failureDelayed == mismatch.initial[0x1030U]);
    assert(mismatch.delays == 1);
    assert(F::restorePermissiveSimulationOnly(bus(mismatch), journal, report));
    assert(mismatch.registers == mismatch.initial);

    // Replay the reported real AR9287 failure: first three selector writes,
    // then 21 successful mode entries and failure on mode entry index 21.
    Fake mode22;
    mode22.ignoreWriteAt = 25;
    assert(run(mode22, journal, report) == F::Result::VerifyFailure);
    assert(report.iniWritten == 21 && report.armed == 25 &&
           report.verified == 24 && report.failureINIIndex == 21);
    assert(report.failureOffset == 0x9864U &&
           report.failureExpected == 0x0001ce00U);
    assert(report.failureImmediate == mode22.initial[0x9864U] &&
           report.failureDelayed == mode22.initial[0x9864U]);
    assert(F::restorePermissiveSimulationOnly(bus(mode22), journal, report));
    assert(mode22.registers == mode22.initial);

    // Replay the physical AR9287 result, where the CCA noise-floor field
    // stayed 0x07e00000 while every configured INI bit read back correctly.
    Fake ccaNoise;
    ccaNoise.preserveCCAMinPower = true;
    ccaNoise.registers[F::kCCAModeRegister] = 0x07e9d4fdU;
    ccaNoise.initial = ccaNoise.registers;
    assert(run(ccaNoise, journal, report) == F::Result::Complete);
    assert(report.iniWritten == 714 && report.armed == 721);
    assert(report.ccaMaskedReadbacks == 1);
    assert(report.ccaRawReadback == 0x07e1ce00U);
    assert(ccaNoise.registers[F::kCCAModeRegister] == 0x07e1ce00U);
    assert(F::restorePermissiveSimulationOnly(bus(ccaNoise), journal, report));
    assert(ccaNoise.registers == ccaNoise.initial);

    // Only the CCA noise-floor bits are allowed to differ. A real failure
    // outside that mask must still stop at INI row 22 and roll everything back.
    Fake ccaCorrupt;
    ccaCorrupt.preserveCCAMinPower = true;
    ccaCorrupt.corruptCCAWritableBits = 0x00000100U;
    ccaCorrupt.registers[F::kCCAModeRegister] = 0x07e9d4fdU;
    ccaCorrupt.initial = ccaCorrupt.registers;
    assert(run(ccaCorrupt, journal, report) == F::Result::VerifyFailure);
    assert(report.failureINIIndex == 21 && report.iniWritten == 21);
    assert(report.ccaMaskedReadbacks == 0 && report.armed == 25);
    assert(report.failureImmediate == 0x07e1cf00U);
    assert(F::restorePermissiveSimulationOnly(bus(ccaCorrupt), journal, report));
    assert(ccaCorrupt.registers == ccaCorrupt.initial);

    // Replay the actual 0.0.24 AR9287 failure: mode row 32 at 0xc968
    // reads zero immediately and after 100 us, despite a successful write.
    // 0.0.25 must collect additional read-only evidence, then STILL fail
    // and roll back all 35 snapshots (no chainmask/synth writes).
    Fake c968Zero;
    c968Zero.zeroC968Readback = true;
    c968Zero.registers[F::kC968ModeRegister] = 0;
    c968Zero.initial = c968Zero.registers;
    assert(run(c968Zero, journal, report) == F::Result::VerifyFailure);
    assert(report.stage == F::Stage::Mode && report.iniWritten == 31);
    assert(report.failureINIIndex == 31 && report.failureOffset == F::kC968ModeRegister);
    assert(report.failureExpected == F::kC968ModeINIValue);
    assert(report.armed == 35 && report.verified == 34 && report.chainWritten == 0);
    assert(!report.synthesizerWritten && report.ccaMaskedReadbacks == 0);
    assert(report.failurePrevious == 0 && report.failureImmediate == 0 &&
           report.failureDelayed == 0);
    assert(report.c968DiagnosticCaptured && report.c968ExtraReadValid &&
           report.c968ExtraRead == 0);
    assert(report.c968PreviousModeValid && report.c968PreviousMode == 0x00000210);
    assert(report.c968PHYActiveValid && report.c968PHYActive == 0);
    assert(c968Zero.delays == 2 && c968Zero.writeCount == 35);
    assert(F::restorePermissiveSimulationOnly(bus(c968Zero), journal, report));
    assert(report.restored == 35 && c968Zero.registers == c968Zero.initial);

    // A separately gated survey tolerates *only* bounded INI readback
    // discrepancies, captures them, completes the known table/programming
    // path and returns a non-success status requiring immediate rollback.
    Fake c968Survey;
    c968Survey.zeroC968Readback = true;
    c968Survey.registers[F::kC968ModeRegister] = 0;
    c968Survey.initial = c968Survey.registers;
    assert(run(c968Survey, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    assert(report.surveyEnabled && report.stage == F::Stage::Complete);
    assert(report.iniWritten == 714 && report.chainWritten == 3 &&
           report.synthesizerWritten && report.armed == 721);
    assert(report.surveyMismatchCount == 1 && !report.surveyLimitReached);
    assert(report.surveyTotalMismatches == 1 && report.surveyModeMismatches == 1);
    const auto &m = report.surveyMismatches[0];
    assert(m.iniIndex == 31 && m.stage == F::Stage::Mode &&
           m.offset == F::kC968ModeRegister &&
           m.expected == F::kC968ModeINIValue && m.observed == 0);
    assert(report.surveyDeferredReached && report.surveyDeferredC968Valid &&
           report.surveyDeferredC968Readback == 0);
    assert(report.surveyDeferredCompared > 0 &&
           report.surveyDeferredMismatchCount >= 1 &&
           report.surveyDeferredReadFailureCount == 0);
    assert(report.surveyDeferredSampleCount >= 1);
    assert(report.surveyNeighborValid[3] &&
           report.surveyNeighborReadback[3] == 0);
    assert(report.surveyDeferredPreviousModeValid &&
           report.surveyDeferredPreviousModeReadback == 0x210);
    assert(report.surveyDeferredPHYActiveValid &&
           report.surveyDeferredPHYActiveReadback == 0);
    assert(c968Survey.registers[Ath9k::AR9287ChannelPlan::kPHYActive] == 0);
    assert(F::restorePermissiveSimulationOnly(bus(c968Survey), journal, report));
    assert(report.restored == 721 && c968Survey.registers == c968Survey.initial);
    assert(report.restoredUnverified >= 1);

    // A register can return the genuine pre-write value, but read back zero
    // after its INI write and after its restoration. In survey mode only, a
    // successful restore callback is accepted with explicit UNVERIFIED count.
    Fake opaqueRestore;
    opaqueRestore.c968UnverifiableAfterWrite = true;
    assert(run(opaqueRestore, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    assert(report.surveyMismatchCount == 1 &&
           report.surveyMismatches[0].offset == F::kC968ModeRegister);
    assert(F::restorePermissiveSimulationOnly(bus(opaqueRestore), journal, report));
    assert(report.restoredUnverified >= 1);
    assert(opaqueRestore.registers == opaqueRestore.initial);

    Fake cleanSurvey;
    assert(run(cleanSurvey, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    assert(report.surveyMismatchCount == 0 && report.surveyDeferredReached);
    assert(report.surveyDeferredMismatchCount == 0);
    assert(F::restorePermissiveSimulationOnly(bus(cleanSurvey), journal, report));
    assert(report.restoredUnverified > 0); // analog-shift INI has no exact readback
    assert(cleanSurvey.registers == cleanSurvey.initial);

    // Eight is an IORegistry SAMPLE limit, never a reason to stop the
    // explicitly opted-in, always-rolled-back INI survey. Keep full totals.
    Fake surveyOverflow;
    surveyOverflow.ignoreFirstModeWrites = true;
    assert(run(surveyOverflow, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    assert(report.surveyEnabled && !report.surveyLimitReached &&
           report.surveyMismatchCount == F::kSurveyMaxMismatches &&
           report.surveyTotalMismatches > F::kSurveyMaxMismatches);
    assert(report.iniWritten == 714 && report.armed == 721 &&
           report.stage == F::Stage::Complete && report.synthesizerWritten);
    assert(report.surveyDeferredReached);
    assert(F::restorePermissiveSimulationOnly(bus(surveyOverflow), journal, report));
    assert(report.restored == 721 && surveyOverflow.registers == surveyOverflow.initial);

    // Physical RX-gain registers often read zero while PHY_ACTIVE=0.
    // Model ALL 258 RX-gain rows as opaque to demonstrate that the journal,
    // survey totals and deferred read-only sweep work past row 50.
    Fake rxOpaque;
    rxOpaque.zeroRXGainReadback = true;
    for (size_t index = I::kModeCount;
         index < I::kModeCount + I::kRXGainCount; ++index)
        rxOpaque.registers[I::at(index).offset] = 0;
    rxOpaque.zeroC968Readback = true;
    rxOpaque.dynamic99BCReadback = true;
    rxOpaque.registers[F::kC968ModeRegister] = 0;
    rxOpaque.initial = rxOpaque.registers;
    assert(run(rxOpaque, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    assert(report.iniWritten == 714 && report.chainWritten == 3 &&
           report.synthesizerWritten && report.surveyDeferredReached);
    assert(report.surveyRXGainMismatches > F::kSurveyMaxMismatches);
    assert(report.surveyModeMismatches >= 2);
    assert(report.surveyTotalMismatches > report.surveyMismatchCount);
    assert(report.surveyDeferredC968Valid && report.surveyDeferredC968Readback == 0);
    assert(report.surveyDeferredMismatchCount > F::kSurveyMaxMismatches);
    assert(F::restorePermissiveSimulationOnly(bus(rxOpaque), journal, report));
    assert(report.restored == F::kJournalCapacity - 1 &&
           report.restoredUnverified > F::kSurveyMaxMismatches &&
           rxOpaque.registers == rxOpaque.initial);

    // Compare two real-world possibilities on the *same* INI program:
    // a C968 register becoming readable when PHY_ACTIVE=1, and one whose
    // readback remains zero even while PHY_ACTIVE reads one. Neither result
    // is equivalent to a calibrated/receiving radio.
    Fake readableWithPHY;
    readableWithPHY.zeroC968UntilPHYActive = true;
    readableWithPHY.registers[F::kC968ModeRegister] = 0;
    readableWithPHY.initial = readableWithPHY.registers;
    assert(run(readableWithPHY, journal, report, true, false, 3, false, true) ==
           F::Result::PrerequisitesMissing);
    assert(readableWithPHY.writeCount == 0);
    assert(run(readableWithPHY, journal, report, true, false, 3, true, true) ==
           F::Result::SurveyComplete);
    assert(report.stage == F::Stage::Complete);
    assert(report.armed == F::kJournalCapacity && report.phyProbeRequested &&
           report.phyProbeStarted && report.phyProbeCompleted);
    assert(report.phyProbeActiveValid && report.phyProbeActiveReadback == 1);
    assert(report.surveyDeferredC968Readback == 0 &&
           report.phyProbeC968Valid &&
           report.phyProbeC968Readback == F::kC968ModeINIValue);
    assert(report.phyProbeDelayValid && report.phyProbeWaitUs >= 100 &&
           report.phyProbeWaitUs <= F::kPHYProbeMaxDelayUs &&
           readableWithPHY.lastDelayUs == report.phyProbeWaitUs);
    assert(report.phyProbeOffVerified && readableWithPHY.sawPHYOn &&
           readableWithPHY.sawPHYOffAfterOn);
    assert(readableWithPHY.registers[Ath9k::AR9287ChannelPlan::kPHYActive] == 0);
    assert(F::restorePermissiveSimulationOnly(bus(readableWithPHY), journal, report));
    assert(report.restored == F::kJournalCapacity &&
           readableWithPHY.registers == readableWithPHY.initial);

    Fake stillOpaque;
    stillOpaque.zeroC968Readback = true;
    stillOpaque.registers[F::kC968ModeRegister] = 0;
    stillOpaque.initial = stillOpaque.registers;
    assert(run(stillOpaque, journal, report, true, false, 3, true, true) ==
           F::Result::SurveyComplete);
    assert(report.phyProbeCompleted && report.phyProbeOffVerified &&
           report.phyProbeC968Valid && report.phyProbeC968Readback == 0);
    assert(F::restorePermissiveSimulationOnly(bus(stillOpaque), journal, report));
    assert(stillOpaque.registers == stillOpaque.initial);

    // Failure AFTER the enable callback must be recoverable: the PHY
    // snapshot was already armed, so rollback deactivates it first.
    Fake enableFailure;
    enableFailure.failWriteAt = F::kJournalCapacity;
    assert(run(enableFailure, journal, report, true, false, 3, true, true) ==
           F::Result::WriteFailure);
    assert(report.stage == F::Stage::PHYProbe && report.phyProbeStarted &&
           !report.phyProbeCompleted);
    assert(F::restorePermissiveSimulationOnly(bus(enableFailure), journal, report));
    assert(enableFailure.sawPHYOffAfterOn &&
           enableFailure.registers == enableFailure.initial);

    // An explicit PHY-OFF callback failure must terminate the pulse and
    // leave the journal for another restore attempt, with no RX/TX activity.
    Fake offFailure;
    offFailure.failRestoreAt = 1;
    assert(run(offFailure, journal, report, true, false, 3, true, true) ==
           F::Result::PHYProbeFailure);
    assert(report.phyProbeStarted && report.phyProbeCompleted &&
           !report.phyProbeOffVerified);
    assert(F::restorePermissiveSimulationOnly(bus(offFailure), journal, report));
    assert(offFailure.registers == offFailure.initial);

    // Restore callback failure must remain fatal even for an unverified row.
    Fake failedOpaqueRestore;
    failedOpaqueRestore.zeroC968Readback = true;
    failedOpaqueRestore.registers[F::kC968ModeRegister] = 0;
    failedOpaqueRestore.initial = failedOpaqueRestore.registers;
    assert(run(failedOpaqueRestore, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    failedOpaqueRestore.failRestoreAt = 1;
    assert(!F::restorePermissiveSimulationOnly(bus(failedOpaqueRestore), journal, report));
    assert(report.result == F::Result::RestoreFailure);
    assert(report.rollbackFailureCaptured &&
           report.rollbackFailureIndex == 720 &&
           report.rollbackFailureOffset == Ath9k::AR9287ChannelPlan::kSynthControl &&
           !report.rollbackFailureWriteSucceeded);

    Fake ignoredRestore;
    assert(run(ignoredRestore, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    ignoredRestore.ignoreRestoreAt = 1;
    assert(!F::restorePermissiveSimulationOnly(bus(ignoredRestore), journal, report));
    assert(report.rollbackFailureCaptured && report.rollbackFailureWriteSucceeded &&
           report.rollbackFailureObservedValid &&
           report.rollbackFailureOffset == Ath9k::AR9287ChannelPlan::kSynthControl &&
           report.rollbackFailureObserved != report.rollbackFailureExpected);

    // Two distinct rollback faults must both appear in the audit, rather
    // than leaving only the first offset visible in IORegistry.
    Fake twoRollbackFailures;
    assert(run(twoRollbackFailures, journal, report, true, false, 3, true) ==
           F::Result::SurveyComplete);
    twoRollbackFailures.failRestoreAt = 1;
    twoRollbackFailures.ignoreRestoreAt = 2;
    assert(!F::restorePermissiveSimulationOnly(bus(twoRollbackFailures), journal, report));
    assert(report.rollbackFailureCount == 2);
    assert(report.rollbackWriteFailureCount == 1);
    assert(report.rollbackValueMismatchCount == 1);
    assert(report.rollbackSampleCount == 2);
    assert(report.rollbackSamples[0].journalIndex == 720);
    assert(!report.rollbackSamples[0].writeSucceeded);
    assert(report.rollbackSamples[1].journalIndex == 719);
    assert(report.rollbackSamples[1].writeSucceeded);
    assert(report.rollbackSamples[1].readValid);

    Fake surveyCCAFailure;
    surveyCCAFailure.preserveCCAMinPower = true;
    surveyCCAFailure.corruptCCAWritableBits = 0x00000100U;
    surveyCCAFailure.registers[F::kCCAModeRegister] = 0x07e9d4fdU;
    surveyCCAFailure.initial = surveyCCAFailure.registers;
    assert(run(surveyCCAFailure, journal, report, true, false, 3, true) ==
           F::Result::VerifyFailure);
    assert(report.surveyMismatchCount == 0 && report.failureINIIndex == 21);
    assert(F::restorePermissiveSimulationOnly(bus(surveyCCAFailure), journal, report));
    assert(surveyCCAFailure.registers == surveyCCAFailure.initial);

    Fake surveyHardFailure;
    surveyHardFailure.failWriteAt = 5;
    assert(run(surveyHardFailure, journal, report, true, false, 3, true) ==
           F::Result::WriteFailure);
    assert(report.surveyMismatchCount == 0 && report.armed == 5);
    assert(F::restorePermissiveSimulationOnly(bus(surveyHardFailure), journal, report));
    assert(surveyHardFailure.registers == surveyHardFailure.initial);

    // A delayed readback matching the expected value is still treated as
    // a failed initial verification; no subsequent registers are written.
    Fake late;
    late.transientReadAtWrite = 25;
    assert(run(late, journal, report) == F::Result::VerifyFailure);
    assert(report.failureINIIndex == 21 && report.iniWritten == 21);
    assert(report.failureImmediateValid && report.failureDelayedValid &&
           report.failureImmediate != report.failureExpected &&
           report.failureDelayed == report.failureExpected);
    assert(late.writeCount == 25 && late.delays == 1);
    assert(F::restorePermissiveSimulationOnly(bus(late), journal, report));
    assert(late.registers == late.initial);

    Fake recovery;
    recovery.failWriteAt = 720;
    recovery.failRestoreAt = 1;
    assert(run(recovery, journal, report) == F::Result::WriteFailure);
    assert(!F::restorePermissiveSimulationOnly(bus(recovery), journal, report));
    assert(report.result == F::Result::RestoreFailure);
    assert(F::restorePermissiveSimulationOnly(bus(recovery), journal, report));
    assert(report.rollbackFailureCount == 0);
    assert(report.restored == report.armed);
    assert(recovery.registers == recovery.initial);

    Fake noPreflight;
    assert(run(noPreflight, journal, report, false) ==
           F::Result::PrerequisitesMissing && noPreflight.writeCount == 0);
    // Reject undersized storage before arming or touching hardware. The
    // longest simulated pulse fills all 722 slots above without overflow.
    Fake shortJournal;
    assert(F::run(bus(shortJournal), Ath9k::decodeSREV(1577727), 3, 3, 65536, true, false,
                  journal, F::kJournalCapacity - 1, report, true, true) ==
           F::Result::InvalidJournal && !shortJournal.armed && !shortJournal.writeCount);
    Fake master;
    assert(run(master, journal, report, true, true) ==
           F::Result::PCIUnsafe && master.writeCount == 0);
    Fake wrongMask;
    assert(run(wrongMask, journal, report, true, false, 1) ==
           F::Result::Unsupported && wrongMask.writeCount == 0);
    Fake active;
    active.registers[Ath9k::AR9287ChannelPlan::kPHYActive] = 1;
    assert(run(active, journal, report) ==
           F::Result::HardwareStateInvalid && active.writeCount == 0);
}
