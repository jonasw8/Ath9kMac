#pragma once

#include "AR9002PowerOn.hpp"

// First experimental AR9287 MAC warm-reset stage. It is run only AFTER the
// RTC power-on stage succeeded. No interrupt-enable, DMA, PLL or PHY writes.
// Sequence: Linux ath9k/hw.c ath9k_hw_set_reset(), PCIe AR9002 warm branch.
namespace Ath9k { namespace AR9002WarmReset {

using Bus = AR9002PowerOn::Bus;

constexpr uint32_t kSyncCause = 0x4028; // non-AR9340 AR_INTR_SYNC_CAUSE
constexpr uint32_t kSyncFaults = 0x3000; // RADM_CPL_TIMEOUT | LOCAL_TIMEOUT
constexpr uint32_t kRTCControlMACWarm = 0x01;
constexpr uint32_t kRTCControlMask = 0x03;
constexpr uint32_t kHoldUs = 100;
constexpr uint32_t kTimeoutUs = 100000;
constexpr uint32_t kPollStepUs = 10;

constexpr bool allowedRead(uint32_t offset)
{
    return offset == AR9002Reset::kRTCStatus ||
           offset == AR9002Reset::kRTCResetControl ||
           offset == AR9002Reset::kHostReset ||
           offset == kSyncCause;
}

constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    return (offset == AR9002Reset::kRTCForceWake && value == 3) ||
           (offset == AR9002Reset::kHostReset && (value == 0 || value == 1)) ||
           (offset == AR9002Reset::kRTCResetControl &&
            (value == 0 || value == kRTCControlMACWarm));
}

enum class Stage : uint8_t {
    None, RTCCheck, ResetCheck, SyncCheck, ForceWake, HostAHB,
    AssertWarm, Hold, DeassertWarm, WaitResetClear, HostRelease,
    VerifyRTC, Complete, Cleanup,
};

enum class Result : uint8_t {
    Complete, InvalidBus, ReadFailure, NotAwake, ResetAlreadyActive,
    HostResetAlreadyActive, SyncTimeoutFault, WriteFailure,
    ResetTimeout, RTCNotAwakeAfter, CleanupComplete, CleanupFailure,
};

struct Report {
    Stage stage = Stage::None;
    Result result = Result::InvalidBus;
    uint32_t initialRTC = 0;
    uint32_t finalRTC = 0;
    uint32_t initialControl = 0;
    uint32_t initialHost = 0;
    uint32_t syncCause = 0;
    uint32_t finalControl = 0;
    uint32_t polls = 0;
    bool initialRead = false;
    bool syncRead = false;
    bool finalRead = false;
    bool touched = false;
};

inline bool warmReady(const Bus &bus)
{
    return bus.owner && bus.read32 && bus.write32 && bus.delayUs;
}

inline bool warmRead(const Bus &bus, uint32_t offset, uint32_t &value)
{
    return allowedRead(offset) && bus.read32(bus.owner, offset, &value) &&
           value != 0xffffffffU;
}

inline bool warmWrite(const Bus &bus, uint32_t offset, uint32_t value, Report &out)
{
    if (!allowedWrite(offset, value))
        return false;
    out.touched = true;
    return bus.write32(bus.owner, offset, value);
}

inline Result run(const Bus &bus, Report &out)
{
    out = {};
    if (!warmReady(bus))
        return out.result = Result::InvalidBus;

    out.stage = Stage::RTCCheck;
    if (!warmRead(bus, AR9002Reset::kRTCStatus, out.initialRTC))
        return out.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(out.initialRTC) != AR9002Reset::kRTCStatusOn)
        return out.result = Result::NotAwake;

    out.stage = Stage::ResetCheck;
    if (!warmRead(bus, AR9002Reset::kRTCResetControl, out.initialControl) ||
        !warmRead(bus, AR9002Reset::kHostReset, out.initialHost))
        return out.result = Result::ReadFailure;
    out.initialRead = true;
    if (out.initialControl & kRTCControlMask)
        return out.result = Result::ResetAlreadyActive;
    if (out.initialHost != 0)
        return out.result = Result::HostResetAlreadyActive;

    out.stage = Stage::SyncCheck;
    if (!warmRead(bus, kSyncCause, out.syncCause))
        return out.result = Result::ReadFailure;
    out.syncRead = true;
    // The full Linux recovery path writes AR_INTR_SYNC_ENABLE and resets
    // HOSTIF. Those operations are intentionally out of scope for 0.0.10.
    if (out.syncCause & kSyncFaults)
        return out.result = Result::SyncTimeoutFault;

    out.stage = Stage::ForceWake;
    if (!warmWrite(bus, AR9002Reset::kRTCForceWake, 3, out))
        return out.result = Result::WriteFailure;
    out.stage = Stage::HostAHB;
    if (!warmWrite(bus, AR9002Reset::kHostReset, 1, out))
        return out.result = Result::WriteFailure;
    out.stage = Stage::AssertWarm;
    if (!warmWrite(bus, AR9002Reset::kRTCResetControl, kRTCControlMACWarm, out))
        return out.result = Result::WriteFailure;
    out.stage = Stage::Hold;
    bus.delayUs(bus.owner, kHoldUs);
    out.stage = Stage::DeassertWarm;
    if (!warmWrite(bus, AR9002Reset::kRTCResetControl, 0, out))
        return out.result = Result::WriteFailure;

    out.stage = Stage::WaitResetClear;
    bool cleared = false;
    for (uint32_t elapsed = 0; elapsed < kTimeoutUs; elapsed += kPollStepUs) {
        if (!warmRead(bus, AR9002Reset::kRTCResetControl, out.finalControl))
            return out.result = Result::ReadFailure;
        ++out.polls;
        out.finalRead = true;
        if ((out.finalControl & kRTCControlMask) == 0) {
            cleared = true;
            break;
        }
        bus.delayUs(bus.owner, kPollStepUs);
    }
    if (!cleared)
        return out.result = Result::ResetTimeout;

    out.stage = Stage::HostRelease;
    if (!warmWrite(bus, AR9002Reset::kHostReset, 0, out))
        return out.result = Result::WriteFailure;

    out.stage = Stage::VerifyRTC;
    if (!warmRead(bus, AR9002Reset::kRTCStatus, out.finalRTC))
        return out.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(out.finalRTC) != AR9002Reset::kRTCStatusOn)
        return out.result = Result::RTCNotAwakeAfter;
    out.stage = Stage::Complete;
    return out.result = Result::Complete;
}

// On any partial failure, deassert the two reset registers and check both.
// The earlier AR9002PowerOn shutdown routine remains the only full power-off
// path and is invoked by the parent service on stop().
inline Result cleanup(const Bus &bus, Report &out)
{
    out = {};
    if (!warmReady(bus))
        return out.result = Result::InvalidBus;
    out.stage = Stage::Cleanup;
    const bool controlWritten = warmWrite(bus, AR9002Reset::kRTCResetControl, 0, out);
    const bool hostWritten = warmWrite(bus, AR9002Reset::kHostReset, 0, out);
    uint32_t control = 0xffffffffU, host = 0xffffffffU;
    const bool controlRead = warmRead(bus, AR9002Reset::kRTCResetControl, control);
    const bool hostRead = warmRead(bus, AR9002Reset::kHostReset, host);
    out.finalControl = control;
    out.finalRead = controlRead;
    return out.result = controlWritten && hostWritten && controlRead && hostRead &&
                        (control & kRTCControlMask) == 0 && host == 0 ?
                        Result::CleanupComplete : Result::CleanupFailure;
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::None: return "not-started";
    case Stage::RTCCheck: return "rtc-check";
    case Stage::ResetCheck: return "reset-check";
    case Stage::SyncCheck: return "sync-check";
    case Stage::ForceWake: return "force-wake";
    case Stage::HostAHB: return "host-ahb";
    case Stage::AssertWarm: return "assert-mac-warm";
    case Stage::Hold: return "warm-reset-hold";
    case Stage::DeassertWarm: return "deassert-mac-warm";
    case Stage::WaitResetClear: return "wait-reset-clear";
    case Stage::HostRelease: return "host-release";
    case Stage::VerifyRTC: return "verify-rtc";
    case Stage::Complete: return "complete";
    case Stage::Cleanup: return "cleanup";
    }
    return "unknown-stage";
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::Complete: return "warm-reset-complete";
    case Result::InvalidBus: return "bus-unavailable";
    case Result::ReadFailure: return "read-failed";
    case Result::NotAwake: return "rtc-not-awake";
    case Result::ResetAlreadyActive: return "reset-already-active";
    case Result::HostResetAlreadyActive: return "host-reset-already-active";
    case Result::SyncTimeoutFault: return "sync-timeout-fault";
    case Result::WriteFailure: return "write-failed";
    case Result::ResetTimeout: return "warm-reset-timeout";
    case Result::RTCNotAwakeAfter: return "rtc-lost-after-reset";
    case Result::CleanupComplete: return "reset-deasserted";
    case Result::CleanupFailure: return "reset-cleanup-failed";
    }
    return "unknown-result";
}

} } // namespace Ath9k::AR9002WarmReset
