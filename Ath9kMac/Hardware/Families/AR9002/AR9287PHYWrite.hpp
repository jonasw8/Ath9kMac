#pragma once

#include "AR9287INIPlan.hpp"
#include "AR9002PLL.hpp"

// Deliberately narrow AR9287 PHY MMIO experiment. The first write in Linux
// ar5008_hw_process_ini() is AR_PHY(0) = 7 to select baseband/analog-shift
// access. Here we snapshot, write, verify, and IMMEDIATELY restore just that
// one register; no ADDAC, gain, calibration, RF or channel registers follow.
// This is NOT a valid operating PHY configuration or a full INI application.
namespace Ath9k { namespace AR9287PHYWrite {

constexpr uint32_t kPHYBase = 0x9800;
constexpr uint32_t kPHYSelectValue = 0x00000007;

struct Bus {
    void *owner;
    bool (*read32)(void *, uint32_t, uint32_t *);
    bool (*write32)(void *, uint32_t, uint32_t);
    bool (*armRestore)(void *, uint32_t);
    bool (*restore32)(void *, uint32_t, uint32_t);
};

constexpr bool allowedRead(uint32_t offset)
{
    return offset == kPHYBase || AR9002PLL::allowedRead(offset);
}

constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    return offset == kPHYBase && value == kPHYSelectValue;
}

enum class Stage : uint8_t {
    None, Preflight, RTCCheck, ResetCheck, ClockCheck, Snapshot,
    ArmRestore, Write, VerifyWrite, Restore, VerifyRestore, Complete,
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
    uint32_t initialValue = 0;
    uint32_t writtenReadback = 0;
    uint32_t restoredReadback = 0;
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
    report.stage = Stage::Restore;
    report.restoreAttempted = true;
    const bool wrote = bus.restore32(bus.owner, kPHYBase, report.initialValue);
    report.stage = Stage::VerifyRestore;
    report.restored = wrote &&
        read(bus, kPHYBase, report.restoredReadback) &&
        report.restoredReadback == report.initialValue;
    return report.restored;
}

inline Result run(const Bus &bus, const SiliconRevision &silicon,
                  uint8_t txMask, uint8_t rxMask, uint64_t barLength,
                  bool prerequisitesVerified, Report &report)
{
    report = {};
    if (!bus.owner || !bus.read32 || !bus.write32 ||
        !bus.armRestore || !bus.restore32)
        return report.result = Result::InvalidBus;
    report.stage = Stage::Preflight;
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return report.result = Result::UnsupportedSilicon;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return report.result = Result::InvalidChains;
    if (!prerequisitesVerified)
        return report.result = Result::PrerequisitesMissing;
    if (barLength < AR9287PHYPlan::kBARBytesMin)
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
    if (!read(bus, kPHYBase, report.initialValue))
        return report.result = Result::ReadFailure;
    report.snapshotValid = true;

    report.stage = Stage::ArmRestore;
    if (!bus.armRestore(bus.owner, report.initialValue))
        return report.result = Result::ArmRestoreFailure;

    report.stage = Stage::Write;
    // Flag touched before invoking the callback: a failed write may have
    // reached the device. Always try recovery after a write was attempted.
    report.touched = true;
    if (!allowedWrite(kPHYBase, kPHYSelectValue) ||
        !bus.write32(bus.owner, kPHYBase, kPHYSelectValue)) {
        report.result = Result::WriteFailure;
        restore(bus, report);
        return report.result;
    }
    report.writeAccepted = true;

    report.stage = Stage::VerifyWrite;
    if (!read(bus, kPHYBase, report.writtenReadback)) {
        report.result = Result::ReadFailure;
        restore(bus, report);
        return report.result;
    }
    if (report.writtenReadback != kPHYSelectValue) {
        report.result = Result::ReadbackMismatch;
        restore(bus, report);
        return report.result;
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
    case Stage::Write: return "write";
    case Stage::VerifyWrite: return "verify-write";
    case Stage::Restore: return "restore";
    case Stage::VerifyRestore: return "verify-restore";
    case Stage::Complete: return "complete";
    }
    return "unknown-stage";
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::CompleteRestored: return "phy-select-write-restored";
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

} } // namespace Ath9k::AR9287PHYWrite
