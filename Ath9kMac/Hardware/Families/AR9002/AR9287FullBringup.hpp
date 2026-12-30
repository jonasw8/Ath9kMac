#pragma once

#include "AR9002PLL.hpp"
#include "AR9002WarmReset.hpp"
#include "AR9287ADDAC.hpp"
#include "AR9287ChainmaskTest.hpp"
#include "AR9287INIBulkPlan.hpp"
#include "AR9287ChannelPlan.hpp"

// Experimental INI programming; the real macOS driver blocks PHY activation
// until RF/board power/calibration are validated. It NEVER enables PCI bus
// mastering, interrupts, DMA or TX, and does not assert PHY calibration.
// Its register journal must remain allocated until the driver is stopped.
namespace Ath9k { namespace AR9287FullBringup {

constexpr size_t kJournalCapacity = AR9287INIBulkPlan::kTotalCount + 8;
constexpr uint32_t kPHYSelect = AR9287ADDAC::kPHYBase;
constexpr uint32_t kPHYSelectValue = 7;
constexpr uint32_t kADCSerial = AR9287ADDAC::kADCSerialControl;
constexpr uint32_t kADCExternal = 1;
constexpr uint32_t kADCInternal = 0;
constexpr uint32_t kDiagnosticReadbackDelayUs = 100;
// Linux ar5008_hw_init_bb / ath9k_hw_synth_delay: AR_PHY_RX_DELAY (0x9914)
// is in 100 ns units and HT20 uses /10 to convert to microseconds, plus
// BASE_ACTIVATE_DELAY (100 us). Bounded here to one short diagnostic pulse.
constexpr uint32_t kPHYRXDelay = 0x9914;
constexpr uint32_t kPHYRXDelayMask = 0x00003fff;
constexpr uint32_t kPHYActivationBaseDelayUs = 100;
constexpr uint32_t kPHYProbeMaxDelayUs = 1800;
constexpr uint32_t kPHYProbeRXGainSample = 0x9a00;
constexpr uint32_t kPHYProbeModeSample = 0x99bc;
constexpr uint32_t phyProbeDelayUs(uint32_t rxDelay)
{
    const uint32_t calculated = (rxDelay & kPHYRXDelayMask) / 10U +
        kPHYActivationBaseDelayUs;
    return calculated > kPHYProbeMaxDelayUs ? kPHYProbeMaxDelayUs : calculated;
}
// Linux ath9k/ar9002_phy.h: AR_PHY_CCA and AR9280_PHY_MINCCA_PWR.
// The real AR9287 returned 0x07e1ce00 after the mode INI wrote 0x0001ce00:
// the extra 0x07e00000 lies wholly inside the reported MINCCA power field.
// Ignore that field ONLY for this exact mode-table value; strict mode
// retains exact verification for other non-analog INI rows.
constexpr uint32_t kCCAModeRegister = 0x9864;
constexpr uint32_t kCCAModeINIValue = 0x0001ce00;
constexpr uint32_t kCCAMinPowerFieldMask = 0x1ff00000;
// The real AR9287 returned zero for this INI mode entry despite the MMIO
// callback succeeding. The Linux INI writer does not assert per-row readback.
// Strict mode treats the mismatched readback as a HARD failure. An explicitly
// opted-in survey records it as unverified and MUST roll back afterwards.
constexpr uint32_t kC968ModeRegister = 0xc968;
constexpr uint32_t kC968ModeINIValue = 0x000003ce;
constexpr uint32_t kC968PreviousModeRegister = 0x9964;
constexpr uint32_t kC968DiagnosticExtraDelayUs = 1000;
constexpr uint32_t kSurveyNeighborOffsets[4] = {
    0x9968, 0xa968, 0xb968, kC968ModeRegister
};
// The eight-element limit bounds only the diagnostic sample in IORegistry,
// not the number of INI rows we may inspect. An opted-in survey records the
// TOTAL mismatches per stage, then rolls back even after a complete walk.
// MMIO callback failures and protected controls are always fatal.
constexpr size_t kSurveyMaxMismatches = 8;
constexpr size_t kRollbackSampleLimit = 8;
// A pre-write MMIO read is NOT a trustworthy snapshot for all RF registers.
// Unsafe snapshots must NEVER be replayed by the real kernel recovery path.
constexpr uint32_t kSLP32Mode = 0x8244U; // dynamic bit 24 observed on hardware


enum class ReadbackPolicy : uint8_t {
    Exact, MaskedCCA, DiagnosticC968, UnverifiedAnalog,
    DelayedPHYActivation
};

constexpr ReadbackPolicy iniReadbackPolicy(uint32_t offset, uint32_t value,
                                         bool analog)
{
    return analog ? ReadbackPolicy::UnverifiedAnalog :
        offset == kCCAModeRegister && value == kCCAModeINIValue
            ? ReadbackPolicy::MaskedCCA :
        offset == kC968ModeRegister && value == kC968ModeINIValue
            ? ReadbackPolicy::DiagnosticC968 : ReadbackPolicy::Exact;
}

constexpr uint32_t writeReadbackMask(uint32_t offset, uint32_t expected)
{
    return offset == kCCAModeRegister && expected == kCCAModeINIValue
        ? ~kCCAMinPowerFieldMask : 0xffffffffU;
}

constexpr uint32_t restoreReadbackMask(uint32_t offset)
{
    return offset == kCCAModeRegister ? ~kCCAMinPowerFieldMask : 0xffffffffU;
}

struct JournalEntry {
    uint32_t offset = 0;
    uint32_t previous = 0;
    // Per-write audit survives until stop/recovery, including mismatches
    // omitted from the bounded IORegistry sample. Never infer verification
    // from a write/restore callback succeeding.
    bool readbackUnverified = false;
    bool snapshotTrusted = true; // conservative pre-write value classification
};

struct Bus {
    void *owner = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*arm)(void *, size_t) = nullptr;
    bool (*write32)(void *, uint32_t, uint32_t) = nullptr;
    bool (*restore32)(void *, uint32_t, uint32_t) = nullptr;
    void (*delay)(void *, uint32_t) = nullptr;
};

enum class Stage : uint8_t {
    Preflight, PHYSelect, ADDAC, Mode, RXGain, TXGain, Common,
    CCK, Chainmask, Synthesizer, PHYProbe, Complete
};

enum class Result : uint8_t {
    Complete, Disabled, InvalidBus, InvalidJournal, Unsupported,
    PrerequisitesMissing, PCIUnsafe, BARInvalid, PlanInvalid,
    HardwareStateInvalid, ReadFailure, WriteFailure, VerifyFailure,
    RestoreFailure, SurveyComplete, SurveyLimitReached, PHYProbeFailure
};

struct SurveyMismatch {
    size_t iniIndex = AR9287INIBulkPlan::kTotalCount;
    Stage stage = Stage::Preflight;
    uint32_t offset = 0;
    uint32_t expected = 0;
    uint32_t observed = 0;
};

struct RollbackMismatch {
    size_t journalIndex = 0;
    uint32_t offset = 0;
    uint32_t expected = 0;
    uint32_t observed = 0;
    bool readValid = false;
    bool writeSucceeded = false;
    bool opaqueReadback = false;
    bool restoreSkipped = false;
};

struct Report {
    Result result = Result::Disabled;
    Stage stage = Stage::Preflight;
    size_t armed = 0;
    size_t iniWritten = 0;
    size_t verified = 0;
    size_t ccaMaskedReadbacks = 0;
    uint32_t ccaRawReadback = 0;
    bool c968DiagnosticCaptured = false;
    bool c968ExtraReadValid = false;
    uint32_t c968ExtraRead = 0;
    bool c968PreviousModeValid = false;
    uint32_t c968PreviousMode = 0;
    bool c968PHYActiveValid = false;
    uint32_t c968PHYActive = 0;
    bool surveyEnabled = false;
    size_t surveyTotalMismatches = 0;
    size_t surveyMismatchCount = 0;
    size_t surveyModeMismatches = 0;
    size_t surveyRXGainMismatches = 0;
    size_t surveyTXGainMismatches = 0;
    size_t surveyCommonMismatches = 0;
    size_t surveyCCKMismatches = 0;
    SurveyMismatch surveyMismatches[kSurveyMaxMismatches] = {};
    // Deprecated compatibility field: the number of SAMPLE slots no longer
    // causes an early abort; the walk can report any number of mismatches.
    bool surveyLimitReached = false;
    bool surveyNeighborValid[4] = {};
    uint32_t surveyNeighborReadback[4] = {};
    bool surveyDeferredReached = false;
    size_t surveyDeferredCompared = 0;
    size_t surveyDeferredMismatchCount = 0;
    size_t surveyDeferredReadFailureCount = 0;
    size_t surveyDeferredSampleCount = 0;
    SurveyMismatch surveyDeferredSamples[kSurveyMaxMismatches] = {};
    bool surveyDeferredC968Valid = false;
    uint32_t surveyDeferredC968Readback = 0;
    bool surveyDeferredPreviousModeValid = false;
    uint32_t surveyDeferredPreviousModeReadback = 0;
    bool surveyDeferredPHYActiveValid = false;
    uint32_t surveyDeferredPHYActiveReadback = 0;
    size_t chainWritten = 0;
    size_t restored = 0;
    size_t restoredUnverified = 0;
    bool synthesizerWritten = false;
    bool restoreAttempted = false;
    bool restoreVerified = false;
    uint32_t synthesizerValue = 0;
    // One-shot PHY pulse diagnostics, never a persistent PHY initialized flag.
    bool phyProbeRequested = false;
    bool phyProbeStarted = false;
    bool phyProbeCompleted = false;
    bool phyProbeOffWritten = false;
    bool phyProbeOffVerified = false;
    bool phyProbeDelayValid = false;
    uint32_t phyProbeRXDelayRaw = 0;
    uint32_t phyProbeWaitUs = 0;
    bool phyProbeActiveValid = false;
    uint32_t phyProbeActiveReadback = 0;
    bool phyProbeC968Valid = false;
    uint32_t phyProbeC968Readback = 0;
    bool phyProbeRXGainValid = false;
    uint32_t phyProbeRXGainReadback = 0;
    bool phyProbeModeValid = false;
    uint32_t phyProbeModeReadback = 0;
    size_t rollbackFailureCount = 0;
    size_t rollbackWriteFailureCount = 0;
    size_t rollbackReadFailureCount = 0;
    size_t rollbackValueMismatchCount = 0;
    size_t rollbackSampleCount = 0;
    size_t rollbackUnsafeSnapshotsSkipped = 0;
    RollbackMismatch rollbackSamples[kRollbackSampleLimit] = {};
    bool rollbackFailureCaptured = false;
    size_t rollbackFailureIndex = 0;
    uint32_t rollbackFailureOffset = 0;
    uint32_t rollbackFailureExpected = 0;
    uint32_t rollbackFailureObserved = 0;
    bool rollbackFailureObservedValid = false;
    bool rollbackFailureWriteSucceeded = false;
    bool rollbackFailureUnverified = false;
    // Strict-mode failures are kept independently of rollback. In survey
    // mode a mismatch means UNVERIFIED, not a confirmed hardware write.
    size_t iniIndex = AR9287INIBulkPlan::kTotalCount; // zero-based; sentinel when not INI
    size_t failureINIIndex = AR9287INIBulkPlan::kTotalCount;
    size_t failureJournalIndex = 0;
    uint32_t failureOffset = 0;
    uint32_t failureExpected = 0;
    uint32_t failurePrevious = 0;
    uint32_t failureImmediate = 0;
    uint32_t failureDelayed = 0;
    bool failureCaptured = false;
    bool failurePreviousValid = false;
    bool failureImmediateValid = false;
    bool failureDelayedValid = false;
};

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::Complete: return "ini-714-chain-2x2-synth-2412-programmed-phy-off";
    case Result::Disabled: return "disabled";
    case Result::InvalidBus: return "invalid-io-callbacks";
    case Result::InvalidJournal: return "missing-restore-journal";
    case Result::Unsupported: return "unsupported-silicon-or-profile";
    case Result::PrerequisitesMissing: return "preflight-incomplete";
    case Result::PCIUnsafe: return "pci-command-unsafe";
    case Result::BARInvalid: return "invalid-bar0";
    case Result::PlanInvalid: return "ini-plan-invalid";
    case Result::HardwareStateInvalid: return "rtc-reset-pll-or-phy-state-invalid";
    case Result::ReadFailure: return "mmio-read-failed";
    case Result::WriteFailure: return "mmio-write-failed";
    case Result::VerifyFailure: return "mmio-readback-mismatch";
    case Result::RestoreFailure: return "restore-incomplete";
    case Result::SurveyComplete: return "survey-complete-rollback-required";
    case Result::SurveyLimitReached: return "survey-mismatch-limit-reached";
    case Result::PHYProbeFailure: return "phy-probe-readback-or-disable-failed";
    }
    return "unknown";
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::Preflight: return "preflight";
    case Stage::PHYSelect: return "phy-select";
    case Stage::ADDAC: return "addac-selector";
    case Stage::Mode: return "ini-mode";
    case Stage::RXGain: return "ini-rxgain";
    case Stage::TXGain: return "ini-txgain";
    case Stage::Common: return "ini-common";
    case Stage::CCK: return "cck-normal";
    case Stage::Chainmask: return "chainmask";
    case Stage::Synthesizer: return "synthesizer";
    case Stage::PHYProbe: return "phy-probe";
    case Stage::Complete: return "complete";
    }
    return "unknown";
}

constexpr bool allowedTableRow(uint32_t offset, uint32_t value)
{
    // Linux's common table contains the PHY_OFF value, the internal ADC
    // selector and default 1x1 masks; allow these *specific* entries, then
    // override masks to EEPROM 2x2 after applying all INI rows.
    if (offset == AR9287ChannelPlan::kPHYActive || offset == kADCSerial)
        return value == 0;
    if (offset == AR9287ChainmaskTest::kRXMask ||
        offset == AR9287ChainmaskTest::kCALMask)
        return value == 1;
    if (offset == AR9287ChainmaskTest::kTXSelfgenMask)
        return value == 7;
    return offset != kPHYSelect &&
           offset != AR9287ChannelPlan::kSynthControl &&
           offset != AR9002Reset::kRTCResetControl &&
           offset != AR9002Reset::kHostReset &&
           offset != AR9002Reset::kRTCPLLControl;
}

constexpr bool safeTable()
{
    for (size_t i = 0; i < AR9287INIBulkPlan::kTotalCount; ++i)
        if (!allowedTableRow(AR9287INIBulkPlan::at(i).offset,
                             AR9287INIBulkPlan::at(i).value))
            return false;
    return true;
}
static_assert(safeTable(), "INI table touches protected control registers");

// Survey may continue only for planned non-analog INI data, never for PHY
// activation, selectors, 2x2 control masks, synth, RTC/reset/PLL or CCA bits
// outside their documented dynamic measurement field.
constexpr bool surveyEligible(uint32_t offset, uint32_t value,
                              ReadbackPolicy policy)
{
    return policy != ReadbackPolicy::UnverifiedAnalog &&
           policy != ReadbackPolicy::DelayedPHYActivation &&
           policy != ReadbackPolicy::MaskedCCA &&
           offset != kCCAModeRegister &&
           offset != AR9287ChannelPlan::kPHYActive &&
           offset != kADCSerial && offset != kPHYSelect &&
           offset != AR9287ChainmaskTest::kRXMask &&
           offset != AR9287ChainmaskTest::kCALMask &&
           offset != AR9287ChainmaskTest::kTXSelfgenMask &&
           allowedTableRow(offset, value);
}

constexpr bool trustworthyPreWriteSnapshot(uint32_t offset, Stage stage,
                                            ReadbackPolicy policy)
{
    if (policy == ReadbackPolicy::UnverifiedAnalog ||
        policy == ReadbackPolicy::DiagnosticC968 ||
        stage == Stage::RXGain || stage == Stage::TXGain ||
        offset == kSLP32Mode)
        return false;
    return true;
}

inline bool read(const Bus &bus, uint32_t offset, uint32_t &out)
{
    return bus.read32(bus.owner, offset, &out) && out != 0xffffffffU;
}

inline void captureFailure(Report &out, uint32_t offset, uint32_t expected,
                           uint32_t previous, bool previousValid)
{
    if (out.failureCaptured) return;
    out.failureCaptured = true;
    out.failureINIIndex = out.iniIndex;
    out.failureJournalIndex = out.armed;
    out.failureOffset = offset;
    out.failureExpected = expected;
    out.failurePrevious = previous;
    out.failurePreviousValid = previousValid;
}

// Strictly authorized by the caller, which has validated the profile. An
// 'arm' callback MUST extend the driver's journal visibility BEFORE MMIO.
inline Result writeJournaled(const Bus &bus, JournalEntry *journal,
                            Report &out, uint32_t offset, uint32_t value,
                            ReadbackPolicy policy = ReadbackPolicy::Exact,
                            bool permitSurveyMismatch = false)
{
    if (out.armed >= kJournalCapacity) {
        captureFailure(out, offset, value, 0, false);
        return Result::InvalidJournal;
    }
    uint32_t previous = 0;
    // Unlike RTC/status registers, a data-table register can legitimately
    // contain 0xffffffff (several Linux INI rows program that exact value).
    if (!bus.read32(bus.owner, offset, &previous)) {
        captureFailure(out, offset, value, 0, false);
        return Result::ReadFailure;
    }
    journal[out.armed] = {offset, previous,
        policy == ReadbackPolicy::UnverifiedAnalog,
        trustworthyPreWriteSnapshot(offset, out.stage, policy)};
    if (!bus.arm(bus.owner, out.armed + 1)) {
        captureFailure(out, offset, value, previous, true);
        return Result::InvalidJournal;
    }
    ++out.armed;
    // Do not assume a false callback means the hardware was untouched.
    if (!bus.write32(bus.owner, offset, value)) {
        captureFailure(out, offset, value, previous, true);
        return Result::WriteFailure;
    }
    if (policy != ReadbackPolicy::UnverifiedAnalog &&
        policy != ReadbackPolicy::DelayedPHYActivation) {
        uint32_t actual = 0;
        if (!bus.read32(bus.owner, offset, &actual)) {
            captureFailure(out, offset, value, previous, true);
            return Result::ReadFailure;
        }
        const uint32_t verifyMask = policy == ReadbackPolicy::MaskedCCA
            ? writeReadbackMask(offset, value) : 0xffffffffU;
        if ((actual & verifyMask) != (value & verifyMask)) {
            const bool surveyMismatch = permitSurveyMismatch && out.surveyEnabled;
            if (!surveyMismatch) {
                captureFailure(out, offset, value, previous, true);
                out.failureImmediate = actual;
                out.failureImmediateValid = true;
            }
            if (surveyMismatch) {
                journal[out.armed - 1].readbackUnverified = true;
                journal[out.armed - 1].snapshotTrusted = false;
                ++out.surveyTotalMismatches;
                switch (out.stage) {
                case Stage::Mode: ++out.surveyModeMismatches; break;
                case Stage::RXGain: ++out.surveyRXGainMismatches; break;
                case Stage::TXGain: ++out.surveyTXGainMismatches; break;
                case Stage::Common: ++out.surveyCommonMismatches; break;
                case Stage::CCK: ++out.surveyCCKMismatches; break;
                default: break;
                }
                if (out.surveyMismatchCount < kSurveyMaxMismatches)
                    out.surveyMismatches[out.surveyMismatchCount++] =
                        {out.iniIndex, out.stage, offset, value, actual};
            }
            // The original failure always gets a delayed diagnostic read.
            // C968 also gets these probes during survey; neither can turn a
            // mismatch into a verified write.
            if (!surveyMismatch || policy == ReadbackPolicy::DiagnosticC968) {
                bus.delay(bus.owner, kDiagnosticReadbackDelayUs);
                uint32_t delayed = 0;
                const bool valid = bus.read32(bus.owner, offset, &delayed);
                if (!surveyMismatch) {
                    out.failureDelayedValid = valid;
                    out.failureDelayed = delayed;
                }
            }
            if (policy == ReadbackPolicy::DiagnosticC968) {
                out.c968DiagnosticCaptured = true;
                // Only read known, previously accessed PHY/mode registers.
                // Probes do not write, bypass failure or alter rollback.
                out.c968PreviousModeValid = bus.read32(
                    bus.owner, kC968PreviousModeRegister, &out.c968PreviousMode);
                out.c968PHYActiveValid = bus.read32(
                    bus.owner, AR9287ChannelPlan::kPHYActive, &out.c968PHYActive);
                bus.delay(bus.owner, kC968DiagnosticExtraDelayUs);
                out.c968ExtraReadValid = bus.read32(
                    bus.owner, offset, &out.c968ExtraRead);
            }
            if (!surveyMismatch) return Result::VerifyFailure;
            // A non-latching INI readback cannot silently turn off the PHY
            // or lose RTC readiness before another experimental write.
            uint32_t active = 0, rtc = 0;
            if (!read(bus, AR9287ChannelPlan::kPHYActive, active) ||
                !read(bus, AR9002Reset::kRTCStatus, rtc)) {
                captureFailure(out, offset, value, previous, true);
                return Result::ReadFailure;
            }
            if (active != 0 ||
                AR9002Reset::stateBits(rtc) != AR9002Reset::kRTCStatusOn) {
                captureFailure(out, offset, value, previous, true);
                return Result::HardwareStateInvalid;
            }
            return Result::Complete;
        }
        if (actual != value && policy == ReadbackPolicy::MaskedCCA) {
            ++out.ccaMaskedReadbacks;
            out.ccaRawReadback = actual;
        }
        ++out.verified;
    }
    return Result::Complete;
}

inline Result run(const Bus &bus, const SiliconRevision &silicon,
                  uint8_t txMask, uint8_t rxMask, uint64_t barLength,
                  bool prerequisites, bool pciBusMasterEnabled,
                  JournalEntry *journal, size_t capacity, Report &out,
                  bool surveyEnabled = false, bool phyProbeEnabled = false)
{
    out = Report();
    out.surveyEnabled = surveyEnabled;
    out.phyProbeRequested = phyProbeEnabled;
    out.stage = Stage::Preflight;
    // Probe is not permitted in strict mode: only a full survey can pass the
    // known 0xC968 / RX-gain diagnostic readback differences.
    if (phyProbeEnabled && !surveyEnabled)
        return out.result = Result::PrerequisitesMissing;
    if (!bus.owner || !bus.read32 || !bus.arm || !bus.write32 ||
        !bus.restore32 || !bus.delay)
        return out.result = Result::InvalidBus;
    if (!journal || capacity < kJournalCapacity)
        return out.result = Result::InvalidJournal;
    if (!AR9287PHYPlan::isSupportedRevision(silicon) ||
        txMask != 3 || rxMask != 3)
        return out.result = Result::Unsupported;
    if (!prerequisites)
        return out.result = Result::PrerequisitesMissing;
    if (pciBusMasterEnabled)
        return out.result = Result::PCIUnsafe;
    if (barLength < AR9287INIBulkPlan::kMinimumBARBytes)
        return out.result = Result::BARInvalid;

    AR9287INIBulkPlan::Report plan;
    if (AR9287INIBulkPlan::prepare(silicon, txMask, rxMask, barLength,
                                  true, plan) != AR9287INIBulkPlan::Result::PreparedSimulationOnly ||
        plan.rowCount != AR9287INIBulkPlan::kTotalCount || !safeTable())
        return out.result = Result::PlanInvalid;

    uint32_t rtc = 0, reset = 0, host = 0, sync = 0, pll = 0,
             clock = 0, phyActive = 0;
    if (!read(bus, AR9002Reset::kRTCStatus, rtc) ||
        !read(bus, AR9002Reset::kRTCResetControl, reset) ||
        !read(bus, AR9002Reset::kHostReset, host) ||
        !read(bus, AR9002WarmReset::kSyncCause, sync) ||
        !read(bus, AR9002Reset::kRTCPLLControl, pll) ||
        !read(bus, AR9002PLL::kRTCSleepClock, clock) ||
        !read(bus, AR9287ChannelPlan::kPHYActive, phyActive))
        return out.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(rtc) != AR9002Reset::kRTCStatusOn ||
        (reset & AR9002Reset::kRTCResetMask) || host != 0 ||
        (sync & AR9002WarmReset::kSyncFaults) ||
        pll != AR9002Reset::kPll2G20 ||
        clock != AR9002PLL::kForceDerivedClock || phyActive != 0)
        return out.result = Result::HardwareStateInvalid;

    if (surveyEnabled) {
        // Four read-only samples BEFORE programming the PHY/INI. A failed
        // neighbor probe is diagnostic, not a reason to write anything new.
        for (size_t i = 0; i < 4; ++i)
            out.surveyNeighborValid[i] = bus.read32(bus.owner,
                kSurveyNeighborOffsets[i], &out.surveyNeighborReadback[i]);
    }

    Result step = Result::Complete;
    out.stage = Stage::PHYSelect;
    step = writeJournaled(bus, journal, out, kPHYSelect, kPHYSelectValue);
    if (step != Result::Complete) return out.result = step;
    out.stage = Stage::ADDAC;
    step = writeJournaled(bus, journal, out, kADCSerial, kADCExternal);
    if (step != Result::Complete) return out.result = step;
    // AR9287 has no legacy ADDAC table. Return to internal register access.
    step = writeJournaled(bus, journal, out, kADCSerial, kADCInternal);
    if (step != Result::Complete) return out.result = step;

    for (size_t i = 0; i < AR9287INIBulkPlan::kProcessINIEntryCount; ++i) {
        out.iniIndex = i;
        const AR9287INIBulkPlan::Row row = AR9287INIBulkPlan::at(i);
        switch (row.segment) {
        case AR9287INIBulkPlan::Segment::Mode: out.stage = Stage::Mode; break;
        case AR9287INIBulkPlan::Segment::RXGain: out.stage = Stage::RXGain; break;
        case AR9287INIBulkPlan::Segment::TXGain: out.stage = Stage::TXGain; break;
        case AR9287INIBulkPlan::Segment::Common: out.stage = Stage::Common; break;
        case AR9287INIBulkPlan::Segment::CCKNormal: out.stage = Stage::CCK; break;
        }
        // Some analog-shift registers are not conventionally readable after
        // programming: journal pre-write snapshots but don't demand readback.
        const bool analog = AR9287INIBulkPlan::classify(row.offset) ==
                            AR9287INIBulkPlan::AddressClass::AnalogShift;
        const ReadbackPolicy policy =
            iniReadbackPolicy(row.offset, row.value, analog);
        step = writeJournaled(bus, journal, out, row.offset, row.value,
                    policy, surveyEnabled && surveyEligible(row.offset, row.value, policy));
        if (step != Result::Complete) return out.result = step;
        ++out.iniWritten;
        if (analog && row.offset < 0x78a0U) bus.delay(bus.owner, 100);
        if ((i & 63U) == 63U) bus.delay(bus.owner, 1);
    }

    out.iniIndex = AR9287INIBulkPlan::kTotalCount;
    out.stage = Stage::Chainmask;
    for (size_t i = 0; i < AR9287ChainmaskTest::kRegisterCount; ++i) {
        step = writeJournaled(bus, journal, out,
            AR9287ChainmaskTest::kOffsets[i], AR9287ChainmaskTest::kMask2x2);
        if (step != Result::Complete) return out.result = step;
        ++out.chainWritten;
    }

    // Linux ar9002_hw_set_channel() selects the AR9287 CCK FIR normal
    // profile as part of selecting a 2.4 GHz channel, not process_ini().
    // This legacy survey keeps the same 714 total rows and journal size.
    out.stage = Stage::CCK;
    for (size_t i = AR9287INIBulkPlan::kProcessINIEntryCount;
         i < AR9287INIBulkPlan::kTotalCount; ++i) {
        out.iniIndex = i;
        const AR9287INIBulkPlan::Row row = AR9287INIBulkPlan::at(i);
        const bool analog = AR9287INIBulkPlan::classify(row.offset) ==
            AR9287INIBulkPlan::AddressClass::AnalogShift;
        const ReadbackPolicy policy = iniReadbackPolicy(row.offset, row.value, analog);
        step = writeJournaled(bus, journal, out, row.offset, row.value,
            policy, surveyEnabled && surveyEligible(row.offset, row.value, policy));
        if (step != Result::Complete) return out.result = step;
        ++out.iniWritten;
    }
    out.iniIndex = AR9287INIBulkPlan::kTotalCount;
    out.stage = Stage::Synthesizer;
    uint32_t currentSynth = 0;
    if (!read(bus, AR9287ChannelPlan::kSynthControl, currentSynth))
        return out.result = Result::ReadFailure;
    const uint32_t target = (currentSynth & 0xc0000000U) |
        AR9287ChannelPlan::synthLow30(AR9287ChannelPlan::frequencyMHz(1));
    step = writeJournaled(bus, journal, out, AR9287ChannelPlan::kSynthControl,
                          target);
    if (step != Result::Complete) return out.result = step;
    out.synthesizerWritten = true;
    out.synthesizerValue = target;
    if (!read(bus, AR9287ChannelPlan::kPHYActive, phyActive) || phyActive != 0)
        return out.result = Result::HardwareStateInvalid;
    if (surveyEnabled) {
        // Deferred read-only sweep AFTER INI, 2x2 masks and synthesizer.
        // Compare only the last INI write at any offset: earlier duplicate
        // rows are legitimately superseded. Exclude analog and the selector,
        // chain, PHY-active registers subsequently changed by other stages.
        // A discrepancy is NOT proof of an unsuccessful earlier MMIO write.
        out.surveyDeferredReached = true;
        for (size_t i = 0; i < AR9287INIBulkPlan::kTotalCount; ++i) {
            const AR9287INIBulkPlan::Row row = AR9287INIBulkPlan::at(i);
            if (AR9287INIBulkPlan::classify(row.offset) ==
                    AR9287INIBulkPlan::AddressClass::AnalogShift ||
                row.offset == AR9287ChannelPlan::kPHYActive ||
                row.offset == kADCSerial || row.offset == kPHYSelect ||
                row.offset == AR9287ChainmaskTest::kRXMask ||
                row.offset == AR9287ChainmaskTest::kCALMask ||
                row.offset == AR9287ChainmaskTest::kTXSelfgenMask)
                continue;
            bool superseded = false;
            for (size_t next = i + 1; next < AR9287INIBulkPlan::kTotalCount;
                 ++next) {
                if (AR9287INIBulkPlan::at(next).offset == row.offset) {
                    superseded = true;
                    break;
                }
            }
            if (superseded) continue;
            uint32_t observed = 0;
            if (!bus.read32(bus.owner, row.offset, &observed)) {
                ++out.surveyDeferredReadFailureCount;
                continue;
            }
            ++out.surveyDeferredCompared;
            const uint32_t mask = writeReadbackMask(row.offset, row.value);
            if ((observed & mask) != (row.value & mask)) {
                ++out.surveyDeferredMismatchCount;
                if (out.surveyDeferredSampleCount < kSurveyMaxMismatches)
                    out.surveyDeferredSamples[out.surveyDeferredSampleCount++] =
                        {i, Stage::Complete, row.offset, row.value, observed};
            }
        }
        out.surveyDeferredC968Valid = bus.read32(bus.owner,
            kC968ModeRegister, &out.surveyDeferredC968Readback);
        out.surveyDeferredPreviousModeValid = bus.read32(bus.owner,
            kC968PreviousModeRegister, &out.surveyDeferredPreviousModeReadback);
        out.surveyDeferredPHYActiveValid = bus.read32(bus.owner,
            AR9287ChannelPlan::kPHYActive, &out.surveyDeferredPHYActiveReadback);
        if (!out.surveyDeferredPHYActiveValid ||
            out.surveyDeferredPHYActiveReadback != 0)
            return out.result = Result::HardwareStateInvalid;
    }
    if (phyProbeEnabled) {
        // The survey's 714 writes + chains + channel synthesizer have
        // finished. This is intentionally NOT the full Linux RF, power and
        // calibration sequence. Record readings while PHY_ACTIVE=1 and
        // immediately return it to zero, even if its readback is unexpected.
        out.stage = Stage::PHYProbe;
        uint32_t rawDelay = 0;
        if (!read(bus, kPHYRXDelay, rawDelay))
            return out.result = Result::ReadFailure;
        out.phyProbeDelayValid = true;
        out.phyProbeRXDelayRaw = rawDelay;
        out.phyProbeWaitUs = phyProbeDelayUs(rawDelay);
        step = writeJournaled(bus, journal, out,
            AR9287ChannelPlan::kPHYActive, 1U,
            ReadbackPolicy::DelayedPHYActivation);
        // The PHY pulse is identified by its explicit journal entry, not by
        // an absolute INI/table size that may change in the next revision.
        out.phyProbeStarted = out.armed > 0 &&
            journal[out.armed - 1].offset == AR9287ChannelPlan::kPHYActive;
        if (step != Result::Complete) {
            // A false MMIO callback might still have reached hardware.
            // Force PHY off immediately, then let the caller retry through
            // the journal before doing any more hardware experiments.
            if (out.phyProbeStarted) {
                out.phyProbeOffWritten = bus.restore32(bus.owner,
                    AR9287ChannelPlan::kPHYActive,
                    journal[out.armed - 1].previous);
                uint32_t off = 0xffffffffU;
                out.phyProbeOffVerified = out.phyProbeOffWritten &&
                    read(bus, AR9287ChannelPlan::kPHYActive, off) && off == 0;
            }
            return out.result = step;
        }
        bus.delay(bus.owner, out.phyProbeWaitUs);
        out.phyProbeActiveValid = bus.read32(bus.owner,
            AR9287ChannelPlan::kPHYActive, &out.phyProbeActiveReadback);
        if (out.phyProbeActiveValid && out.phyProbeActiveReadback == 1U)
            ++out.verified;
        out.phyProbeC968Valid = bus.read32(bus.owner,
            kC968ModeRegister, &out.phyProbeC968Readback);
        out.phyProbeRXGainValid = bus.read32(bus.owner,
            kPHYProbeRXGainSample, &out.phyProbeRXGainReadback);
        out.phyProbeModeValid = bus.read32(bus.owner,
            kPHYProbeModeSample, &out.phyProbeModeReadback);
        out.phyProbeCompleted = true;
        // Restore PHY_ACTIVE before *any* other INI/chain/synth cleanup.
        // The journal also contains this write as the first restore retry.
        out.phyProbeOffWritten = bus.restore32(bus.owner,
            AR9287ChannelPlan::kPHYActive, journal[out.armed - 1].previous);
        uint32_t off = 0xffffffffU;
        out.phyProbeOffVerified = out.phyProbeOffWritten &&
            read(bus, AR9287ChannelPlan::kPHYActive, off) && off == 0;
        if (!out.phyProbeActiveValid || out.phyProbeActiveReadback != 1U ||
            !out.phyProbeC968Valid || !out.phyProbeRXGainValid ||
            !out.phyProbeModeValid || !out.phyProbeOffVerified)
            return out.result = Result::PHYProbeFailure;
    }
    out.stage = Stage::Complete;
    // Survey is NEVER an operational success. Caller rolls back immediately
    // even with zero mismatches; no PHY/network flags should be promoted.
    return out.result = surveyEnabled ? Result::SurveyComplete : Result::Complete;
}

// Caller retains the journal on failure and retries before PLL/RTC shutdown.
#if defined(ATH9K_HOST_TEST_PERMISSIVE_ROLLBACK)
inline bool restorePermissiveSimulationOnly(const Bus &bus,
                                            const JournalEntry *journal, Report &out)
{
    // Each attempt must report its own result. A later retry at stop() must
    // not inherit a previous attempt's failure count or restored count.
    out.restoreAttempted = true;
    out.restoreVerified = false;
    out.restored = 0;
    out.restoredUnverified = 0;
    out.rollbackFailureCaptured = false;
    out.rollbackFailureCount = 0;
    out.rollbackWriteFailureCount = 0;
    out.rollbackReadFailureCount = 0;
    out.rollbackValueMismatchCount = 0;
    out.rollbackSampleCount = 0;
    if (!bus.owner || !bus.read32 || !bus.restore32 || !journal)
        return false;
    bool okay = true;
    for (size_t i = out.armed; i > 0; --i) {
        const JournalEntry &entry = journal[i - 1];
        const bool wrote = bus.restore32(bus.owner, entry.offset, entry.previous);
        // Analog shift registers have write-only / special read semantics.
        uint32_t actual = 0;
        const bool analog = AR9287INIBulkPlan::classify(entry.offset) ==
                            AR9287INIBulkPlan::AddressClass::AnalogShift;
        const bool unverified = entry.readbackUnverified || analog;
        const uint32_t mask = restoreReadbackMask(entry.offset);
        const bool readValid = !unverified &&
            bus.read32(bus.owner, entry.offset, &actual);
        const bool verified = unverified ||
            (readValid && (actual & mask) == (entry.previous & mask));
        if (wrote && verified) {
            ++out.restored;
            if (unverified) ++out.restoredUnverified;
        }
        else {
            okay = false;
            ++out.rollbackFailureCount;
            if (!wrote) ++out.rollbackWriteFailureCount;
            else if (!readValid && !unverified) ++out.rollbackReadFailureCount;
            else ++out.rollbackValueMismatchCount;
            if (out.rollbackSampleCount < kRollbackSampleLimit)
                out.rollbackSamples[out.rollbackSampleCount++] = {
                    i - 1, entry.offset, entry.previous, actual,
                    readValid, wrote, unverified
                };
            if (!out.rollbackFailureCaptured) {
                out.rollbackFailureCaptured = true;
                out.rollbackFailureIndex = i - 1;
                out.rollbackFailureOffset = entry.offset;
                out.rollbackFailureExpected = entry.previous;
                out.rollbackFailureObserved = actual;
                out.rollbackFailureObservedValid = readValid;
                out.rollbackFailureWriteSucceeded = wrote;
                out.rollbackFailureUnverified = unverified;
            }
        }
    }
    out.restoreVerified = okay;
    if (!okay) out.result = Result::RestoreFailure;
    return okay;
}

#endif // ATH9K_HOST_TEST_PERMISSIVE_ROLLBACK

// Fail-closed recovery for the real kernel: never rewrite opaque snapshots.
// This is deliberately NOT a transactional rollback of analog state; if an
// untrusted register was touched, a controlled reinitialization/power cycle
// is needed. We still restore trustworthy registers in reverse order.
inline bool restore(const Bus &bus, const JournalEntry *journal, Report &out)
{
    out.restoreAttempted = true;
    out.restoreVerified = false;
    out.restored = 0;
    out.restoredUnverified = 0;
    out.rollbackFailureCaptured = false;
    out.rollbackFailureCount = 0;
    out.rollbackWriteFailureCount = 0;
    out.rollbackReadFailureCount = 0;
    out.rollbackValueMismatchCount = 0;
    out.rollbackSampleCount = 0;
    out.rollbackUnsafeSnapshotsSkipped = 0;
    if (!bus.owner || !bus.read32 || !bus.restore32 || !journal)
        return false;
    bool complete = true;
    for (size_t i = out.armed; i > 0; --i) {
        const JournalEntry &entry = journal[i - 1];
        bool wrote = false;
        bool readValid = false;
        bool skipped = !entry.snapshotTrusted || entry.readbackUnverified;
        // No entry for this same address can be safely replayed if ANY
        // revision of its snapshot was opaque. Repeated writes can otherwise
        // create a misleading "verified" intermediate state.
        if (!skipped) {
            for (size_t j = 0; j < out.armed; ++j) {
                if (journal[j].offset == entry.offset &&
                    (!journal[j].snapshotTrusted || journal[j].readbackUnverified)) {
                    skipped = true;
                    break;
                }
            }
        }
        uint32_t actual = 0;
        bool verified = false;
        if (skipped) {
            ++out.rollbackUnsafeSnapshotsSkipped;
        } else {
            wrote = bus.restore32(bus.owner, entry.offset, entry.previous);
            if (wrote) {
                readValid = bus.read32(bus.owner, entry.offset, &actual);
                const uint32_t mask = restoreReadbackMask(entry.offset);
                verified = readValid &&
                    (actual & mask) == (entry.previous & mask);
            }
        }
        if (verified) {
            ++out.restored;
            continue;
        }
        complete = false;
        ++out.rollbackFailureCount;
        if (skipped) {
            // Not a write failure: no unsafe snapshot was replayed.
        } else if (!wrote) ++out.rollbackWriteFailureCount;
        else if (!readValid) ++out.rollbackReadFailureCount;
        else ++out.rollbackValueMismatchCount;
        if (out.rollbackSampleCount < kRollbackSampleLimit)
            out.rollbackSamples[out.rollbackSampleCount++] = {
                i - 1, entry.offset, entry.previous, actual,
                readValid, wrote, skipped || entry.readbackUnverified, skipped
            };
        if (!out.rollbackFailureCaptured) {
            out.rollbackFailureCaptured = true;
            out.rollbackFailureIndex = i - 1;
            out.rollbackFailureOffset = entry.offset;
            out.rollbackFailureExpected = entry.previous;
            out.rollbackFailureObserved = actual;
            out.rollbackFailureObservedValid = readValid;
            out.rollbackFailureWriteSucceeded = wrote;
            out.rollbackFailureUnverified = skipped;
        }
    }
    out.restoreVerified = complete;
    if (!complete) out.result = Result::RestoreFailure;
    return complete;
}

} } // namespace Ath9k::AR9287FullBringup
