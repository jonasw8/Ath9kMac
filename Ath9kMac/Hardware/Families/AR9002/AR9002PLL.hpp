#pragma once

#include "AR9002WarmReset.hpp"

// AR9287-only clock setup, after successful RTC power-on and PCIe MAC warm
// reset. Linux ath9k/ar9002_phy.c computes the 2.4 GHz 20 MHz divider and
// ath9k/hw.c writes PLL_CONTROL, waits 100 us, then selects derived clock.
// This is a register-readback experiment, NOT proof of RF PLL lock.
namespace Ath9k { namespace AR9002PLL {

constexpr uint32_t kRTCSleepClock = 0x7048;
constexpr uint32_t kForceDerivedClock = 2;
constexpr uint32_t kSettleUs = 100;

struct Bus {
    void *owner;
    bool (*read32)(void *, uint32_t, uint32_t *);
    bool (*write32)(void *, uint32_t, uint32_t);
    void (*delayUs)(void *, uint32_t);
    // Dedicated callbacks, restricted by the macOS adapter to exactly the
    // values observed during this invocation's verified preflight.
    bool (*armRestore)(void *, uint32_t, uint32_t);
    bool (*restore32)(void *, uint32_t, uint32_t);
};

constexpr bool allowedRead(uint32_t offset)
{
    return AR9002WarmReset::allowedRead(offset) ||
           offset == AR9002Reset::kRTCPLLControl ||
           offset == kRTCSleepClock;
}

constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    return (offset == AR9002Reset::kRTCPLLControl &&
            value == AR9002Reset::kPll2G20) ||
           (offset == kRTCSleepClock && value == kForceDerivedClock);
}

enum class Stage : uint8_t {
    None, RTCCheck, ResetCheck, SyncCheck, Snapshot, ArmRestore,
    ProgramPLL, Settle, VerifyPLL, SwitchDerivedClock, VerifyClock,
    VerifyRTC, Complete, Rollback,
};

enum class Result : uint8_t {
    Complete, InvalidBus, ReadFailure, RTCNotAwake, ResetActive,
    HostResetActive, SyncTimeoutFault, ArmRestoreFailure, WriteFailure,
    ReadbackMismatch, RTCChanged,
};

struct Report {
    Stage stage = Stage::None;
    Result result = Result::InvalidBus;
    uint32_t initialRTC = 0;
    uint32_t finalRTC = 0;
    uint32_t initialPLL = 0;
    uint32_t initialClock = 0;
    uint32_t finalPLL = 0;
    uint32_t finalClock = 0;
    bool originalRead = false;
    bool touched = false;
    bool pllWritten = false;
    bool derivedClockWritten = false;
    bool rollbackAttempted = false;
    bool rollbackSucceeded = false;
};

inline bool pllRead(const Bus &bus, uint32_t offset, uint32_t &value)
{
    return allowedRead(offset) && bus.read32(bus.owner, offset, &value) &&
           value != 0xffffffffU;
}

inline bool pllWrite(const Bus &bus, uint32_t offset, uint32_t value,
                     Report &report)
{
    if (!allowedWrite(offset, value))
        return false;
    report.touched = true;
    return bus.write32(bus.owner, offset, value);
}

inline void rollback(const Bus &bus, Report &report)
{
    if (!report.originalRead || !report.touched || !bus.restore32)
        return;
    report.rollbackAttempted = true;
    const Stage previousStage = report.stage;
    report.stage = Stage::Rollback;
    // Restore the previous clock selection before the previous PLL divider.
    const bool clockOK = bus.restore32(bus.owner, kRTCSleepClock,
                                        report.initialClock);
    const bool pllOK = bus.restore32(bus.owner, AR9002Reset::kRTCPLLControl,
                                      report.initialPLL);
    uint32_t clock = 0, pll = 0;
    report.rollbackSucceeded = clockOK && pllOK &&
        pllRead(bus, kRTCSleepClock, clock) && clock == report.initialClock &&
        pllRead(bus, AR9002Reset::kRTCPLLControl, pll) && pll == report.initialPLL;
    report.stage = previousStage;
}

inline Result run(const Bus &bus, Report &report)
{
    report = {};
    if (!bus.owner || !bus.read32 || !bus.write32 || !bus.delayUs ||
        !bus.armRestore || !bus.restore32)
        return report.result = Result::InvalidBus;

    report.stage = Stage::RTCCheck;
    if (!pllRead(bus, AR9002Reset::kRTCStatus, report.initialRTC))
        return report.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(report.initialRTC) != AR9002Reset::kRTCStatusOn)
        return report.result = Result::RTCNotAwake;

    report.stage = Stage::ResetCheck;
    uint32_t reset = 0, host = 0;
    if (!pllRead(bus, AR9002Reset::kRTCResetControl, reset) ||
        !pllRead(bus, AR9002Reset::kHostReset, host))
        return report.result = Result::ReadFailure;
    if (reset & AR9002Reset::kRTCResetMask)
        return report.result = Result::ResetActive;
    if (host != 0)
        return report.result = Result::HostResetActive;

    report.stage = Stage::SyncCheck;
    uint32_t cause = 0;
    if (!pllRead(bus, AR9002WarmReset::kSyncCause, cause))
        return report.result = Result::ReadFailure;
    if (cause & AR9002WarmReset::kSyncFaults)
        return report.result = Result::SyncTimeoutFault;

    report.stage = Stage::Snapshot;
    if (!pllRead(bus, AR9002Reset::kRTCPLLControl, report.initialPLL) ||
        !pllRead(bus, kRTCSleepClock, report.initialClock))
        return report.result = Result::ReadFailure;
    report.originalRead = true;

    report.stage = Stage::ArmRestore;
    if (!bus.armRestore(bus.owner, report.initialPLL, report.initialClock))
        return report.result = Result::ArmRestoreFailure;

    report.stage = Stage::ProgramPLL;
    if (!pllWrite(bus, AR9002Reset::kRTCPLLControl,
                  AR9002Reset::kPll2G20, report)) {
        report.result = Result::WriteFailure;
        rollback(bus, report);
        return report.result;
    }
    report.pllWritten = true;

    report.stage = Stage::Settle;
    bus.delayUs(bus.owner, kSettleUs);
    report.stage = Stage::VerifyPLL;
    if (!pllRead(bus, AR9002Reset::kRTCPLLControl, report.finalPLL)) {
        report.result = Result::ReadFailure;
        rollback(bus, report);
        return report.result;
    }
    if (report.finalPLL != AR9002Reset::kPll2G20) {
        report.result = Result::ReadbackMismatch;
        rollback(bus, report);
        return report.result;
    }

    report.stage = Stage::SwitchDerivedClock;
    if (!pllWrite(bus, kRTCSleepClock, kForceDerivedClock, report)) {
        report.result = Result::WriteFailure;
        rollback(bus, report);
        return report.result;
    }
    report.derivedClockWritten = true;
    report.stage = Stage::VerifyClock;
    if (!pllRead(bus, kRTCSleepClock, report.finalClock)) {
        report.result = Result::ReadFailure;
        rollback(bus, report);
        return report.result;
    }
    if (report.finalClock != kForceDerivedClock) {
        report.result = Result::ReadbackMismatch;
        rollback(bus, report);
        return report.result;
    }

    report.stage = Stage::VerifyRTC;
    if (!pllRead(bus, AR9002Reset::kRTCStatus, report.finalRTC)) {
        report.result = Result::ReadFailure;
        rollback(bus, report);
        return report.result;
    }
    if (AR9002Reset::stateBits(report.finalRTC) != AR9002Reset::kRTCStatusOn ||
        !pllRead(bus, AR9002Reset::kRTCResetControl, reset) ||
        (reset & AR9002Reset::kRTCResetMask) ||
        !pllRead(bus, AR9002Reset::kHostReset, host) || host != 0) {
        report.result = Result::RTCChanged;
        rollback(bus, report);
        return report.result;
    }
    report.stage = Stage::Complete;
    return report.result = Result::Complete;
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::None: return "not-started";
    case Stage::RTCCheck: return "rtc-check";
    case Stage::ResetCheck: return "reset-check";
    case Stage::SyncCheck: return "sync-check";
    case Stage::Snapshot: return "snapshot";
    case Stage::ArmRestore: return "arm-restore";
    case Stage::ProgramPLL: return "program-pll";
    case Stage::Settle: return "settle";
    case Stage::VerifyPLL: return "verify-pll";
    case Stage::SwitchDerivedClock: return "switch-derived-clock";
    case Stage::VerifyClock: return "verify-derived-clock";
    case Stage::VerifyRTC: return "verify-rtc";
    case Stage::Complete: return "complete";
    case Stage::Rollback: return "rollback";
    }
    return "unknown-stage";
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::Complete: return "pll-registers-verified";
    case Result::InvalidBus: return "bus-unavailable";
    case Result::ReadFailure: return "read-failed";
    case Result::RTCNotAwake: return "rtc-not-awake";
    case Result::ResetActive: return "reset-active";
    case Result::HostResetActive: return "host-reset-active";
    case Result::SyncTimeoutFault: return "sync-timeout-fault";
    case Result::ArmRestoreFailure: return "restore-arming-failed";
    case Result::WriteFailure: return "write-failed";
    case Result::ReadbackMismatch: return "register-readback-mismatch";
    case Result::RTCChanged: return "rtc-or-reset-changed";
    }
    return "unknown-result";
}

} } // namespace Ath9k::AR9002PLL
