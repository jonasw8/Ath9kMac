#pragma once

#include "AR9287PHYWrite.hpp"

// Linux ar5008_hw_process_ini() selects the external ADDAC interface before
// the (optional) iniAddac array, then returns to the internal interface.
// The AR9287 1.1+ branch in ar9002_hw.c has NO legacy iniAddac table.
// This narrow, opt-in experiment tests ONLY the selector transitions;
// it restores both registers immediately. It is not RF/PHY initialization.
namespace Ath9k { namespace AR9287ADDAC {

constexpr uint32_t kPHYBase = AR9287PHYWrite::kPHYBase; // AR_PHY(0)
constexpr uint32_t kADCSerialControl = 0x9830;
constexpr uint32_t kPHYSelect = 7;
constexpr uint32_t kExternalRadio = 1;
constexpr uint32_t kInternalADDAC = 0;

struct Bus {
    void *owner;
    bool (*read32)(void *, uint32_t, uint32_t *);
    bool (*write32)(void *, uint32_t, uint32_t);
    bool (*armRestore)(void *, uint32_t, uint32_t);
    bool (*restore32)(void *, uint32_t, uint32_t);
};

constexpr bool allowedRead(uint32_t offset)
{
    return offset == kPHYBase || offset == kADCSerialControl ||
           AR9287PHYWrite::allowedRead(offset);
}

constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    return (offset == kPHYBase && value == kPHYSelect) ||
           (offset == kADCSerialControl &&
            (value == kExternalRadio || value == kInternalADDAC));
}

enum class Stage : uint8_t {
    None, Preflight, RTCCheck, ResetCheck, ClockCheck, Snapshot,
    ArmRestore, SelectPHY, SelectExternal, SelectInternal,
    RestoreSelector, RestorePHY, VerifyRestore, Complete,
};

enum class Result : uint8_t {
    CompleteRestored, InvalidBus, UnsupportedSilicon, InvalidChains,
    PrerequisitesMissing, WindowTooSmall, ReadFailure, RTCNotAwake,
    ResetActive, HostResetActive, SyncTimeoutFault, PLLNotReady,
    ArmRestoreFailure, WriteFailure, ReadbackMismatch, RestoreFailure,
};

struct Report {
    Stage stage = Stage::None;
    Result result = Result::InvalidBus;
    uint32_t initialRTC = 0;
    uint32_t initialPHY = 0;
    uint32_t initialSelector = 0;
    uint32_t phyReadback = 0;
    uint32_t externalReadback = 0;
    uint32_t internalReadback = 0;
    uint32_t restoredPHY = 0;
    uint32_t restoredSelector = 0;
    bool snapshotValid = false;
    bool touched = false;
    bool writeAccepted = false;
    bool restoreAttempted = false;
    bool restored = false;
};

inline bool read(const Bus &bus, uint32_t offset, uint32_t &value)
{
    return allowedRead(offset) && bus.read32(bus.owner, offset, &value) &&
           value != 0xffffffffU;
}

inline bool restore(const Bus &bus, Report &report)
{
    if (!report.snapshotValid || !report.touched)
        return false;
    report.restoreAttempted = true;
    // Attempt both restores even if the first one fails. The Mac driver
    // keeps its armed token for another attempt during stop() on failure.
    report.stage = Stage::RestoreSelector;
    const bool selectorWritten = bus.restore32(bus.owner, kADCSerialControl,
                                               report.initialSelector);
    report.stage = Stage::RestorePHY;
    const bool phyWritten = bus.restore32(bus.owner, kPHYBase,
                                          report.initialPHY);
    report.stage = Stage::VerifyRestore;
    const bool selectorRead = read(bus, kADCSerialControl, report.restoredSelector);
    const bool phyRead = read(bus, kPHYBase, report.restoredPHY);
    report.restored = selectorWritten && phyWritten && selectorRead && phyRead &&
                      report.restoredSelector == report.initialSelector &&
                      report.restoredPHY == report.initialPHY;
    return report.restored;
}

inline Result run(const Bus &bus, const SiliconRevision &silicon,
                  uint8_t txMask, uint8_t rxMask, uint64_t barLength,
                  bool prerequisitesVerified, Report &report)
{
    report = {};
    if (!bus.owner || !bus.read32 || !bus.write32 || !bus.armRestore ||
        !bus.restore32)
        return report.result = Result::InvalidBus;
    report.stage = Stage::Preflight;
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return report.result = Result::UnsupportedSilicon;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return report.result = Result::InvalidChains;
    if (!prerequisitesVerified)
        return report.result = Result::PrerequisitesMissing;
    if (barLength < AR9287PHYPlan::kBARBytesMin ||
        barLength < static_cast<uint64_t>(kADCSerialControl) + 4U)
        return report.result = Result::WindowTooSmall;

    report.stage = Stage::RTCCheck;
    if (!read(bus, AR9002Reset::kRTCStatus, report.initialRTC))
        return report.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(report.initialRTC) != AR9002Reset::kRTCStatusOn)
        return report.result = Result::RTCNotAwake;

    report.stage = Stage::ResetCheck;
    uint32_t reset = 0, host = 0, sync = 0;
    if (!read(bus, AR9002Reset::kRTCResetControl, reset) ||
        !read(bus, AR9002Reset::kHostReset, host) ||
        !read(bus, AR9002WarmReset::kSyncCause, sync))
        return report.result = Result::ReadFailure;
    if (reset & AR9002Reset::kRTCResetMask)
        return report.result = Result::ResetActive;
    if (host != 0)
        return report.result = Result::HostResetActive;
    if (sync & AR9002WarmReset::kSyncFaults)
        return report.result = Result::SyncTimeoutFault;

    report.stage = Stage::ClockCheck;
    uint32_t pll = 0, clock = 0;
    if (!read(bus, AR9002Reset::kRTCPLLControl, pll) ||
        !read(bus, AR9002PLL::kRTCSleepClock, clock))
        return report.result = Result::ReadFailure;
    if (pll != AR9002Reset::kPll2G20 ||
        clock != AR9002PLL::kForceDerivedClock)
        return report.result = Result::PLLNotReady;

    report.stage = Stage::Snapshot;
    if (!read(bus, kPHYBase, report.initialPHY) ||
        !read(bus, kADCSerialControl, report.initialSelector))
        return report.result = Result::ReadFailure;
    report.snapshotValid = true;

    report.stage = Stage::ArmRestore;
    if (!bus.armRestore(bus.owner, report.initialPHY, report.initialSelector))
        return report.result = Result::ArmRestoreFailure;

    struct WriteStep {
        uint32_t offset;
        uint32_t value;
        Stage stage;
        uint32_t *readback;
    };
    const WriteStep steps[] = {
        {kPHYBase, kPHYSelect, Stage::SelectPHY, &report.phyReadback},
        {kADCSerialControl, kExternalRadio, Stage::SelectExternal, &report.externalReadback},
        {kADCSerialControl, kInternalADDAC, Stage::SelectInternal, &report.internalReadback},
    };

    for (const WriteStep &step : steps) {
        report.stage = step.stage;
        report.touched = true; // Callback may have touched MMIO even if false.
        if (!allowedWrite(step.offset, step.value) ||
            !bus.write32(bus.owner, step.offset, step.value)) {
            report.result = Result::WriteFailure;
            restore(bus, report);
            return report.result;
        }
        report.writeAccepted = true;
        if (!read(bus, step.offset, *step.readback)) {
            report.result = Result::ReadFailure;
            restore(bus, report);
            return report.result;
        }
        if (*step.readback != step.value) {
            report.result = Result::ReadbackMismatch;
            restore(bus, report);
            return report.result;
        }
    }

    if (!restore(bus, report))
        return report.result = Result::RestoreFailure;
    report.stage = Stage::Complete;
    return report.result = Result::CompleteRestored;
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::None: return "not-started";
    case Stage::Preflight: return "preflight";
    case Stage::RTCCheck: return "rtc-check";
    case Stage::ResetCheck: return "reset-check";
    case Stage::ClockCheck: return "clock-check";
    case Stage::Snapshot: return "snapshot";
    case Stage::ArmRestore: return "arm-restore";
    case Stage::SelectPHY: return "select-phy";
    case Stage::SelectExternal: return "select-external";
    case Stage::SelectInternal: return "select-internal";
    case Stage::RestoreSelector: return "restore-selector";
    case Stage::RestorePHY: return "restore-phy";
    case Stage::VerifyRestore: return "verify-restore";
    case Stage::Complete: return "complete";
    }
    return "unknown-stage";
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::CompleteRestored: return "addac-selector-transition-restored";
    case Result::InvalidBus: return "bus-unavailable";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::InvalidChains: return "invalid-eeprom-chain-masks";
    case Result::PrerequisitesMissing: return "prerequisites-not-verified";
    case Result::WindowTooSmall: return "bar0-too-small";
    case Result::ReadFailure: return "register-read-failed";
    case Result::RTCNotAwake: return "rtc-not-awake";
    case Result::ResetActive: return "reset-active";
    case Result::HostResetActive: return "host-reset-active";
    case Result::SyncTimeoutFault: return "sync-timeout-fault";
    case Result::PLLNotReady: return "pll-clock-not-ready";
    case Result::ArmRestoreFailure: return "restore-arming-failed";
    case Result::WriteFailure: return "register-write-failed";
    case Result::ReadbackMismatch: return "write-readback-mismatch";
    case Result::RestoreFailure: return "register-restore-failed";
    }
    return "unknown-result";
}

} } // namespace Ath9k::AR9287ADDAC
