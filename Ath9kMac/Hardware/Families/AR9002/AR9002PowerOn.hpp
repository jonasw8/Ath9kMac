#pragma once

#include "AR9002Reset.hpp"
#include "../../RX/AR9002RXPreflight.hpp"

// Experimental PCIe AR9287 Power-On RTC transition. This deliberately stops
// *before* the MAC warm reset, PLL programming and PHY initialization.
// Based on the AR9002 branch of Linux ath9k_hw_set_reset_power_on().
namespace Ath9k { namespace AR9002PowerOn {

constexpr uint32_t kTimeoutUs = 100000; // Linux AH_WAIT_TIMEOUT
constexpr uint32_t kPollStepUs = 10;    // Linux AH_TIME_QUANTUM
constexpr uint32_t kHostAHB = 0x01;
constexpr uint32_t kHostHostIF = 0x100;
constexpr uint32_t kWakeEnableAndInterrupt = 0x03;
constexpr uint32_t kWakeInterruptOnly = 0x02;

struct Bus {
    void *owner = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*write32)(void *, uint32_t, uint32_t) = nullptr;
    void (*delayUs)(void *, uint32_t) = nullptr;
};

// Whitelist for the writable BAR adapter; no PHY, PLL, EEPROM, or DMA write.
constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    if (offset == AR9002Reset::kRTCForceWake)
        return value == kWakeEnableAndInterrupt || value == kWakeInterruptOnly;
    if (offset == AR9002Reset::kHostReset)
        return value == kHostAHB || value == 0 || value == (kHostAHB | kHostHostIF);
    if (offset == AR9002Reset::kRTCReset)
        return value == 0 || value == 1;
    return false;
}

enum class Stage : uint8_t {
    None,
    InitialRTC,
    ForceWake,
    HostAHB,
    RTCAssert,
    HostRelease,
    RTCRelease,
    WaitAwake,
    Complete,
    Shutdown,
};

enum class Result : uint8_t {
    PoweredOn,
    AlreadyAwake,
    NotShutdown,
    InvalidBus,
    ReadFailure,
    WriteFailure,
    WakeTimeout,
    ShutDown,
    ShutdownFailure,
    ShutdownTimeout,
};

struct Report {
    Stage stage = Stage::None;
    Result result = Result::InvalidBus;
    uint32_t initialRTC = 0;
    uint32_t finalRTC = 0;
    uint32_t polls = 0;
    bool initialRead = false;
    bool finalRead = false;
    bool touched = false;
};

inline bool ready(const Bus &bus)
{
    return bus.owner && bus.read32 && bus.write32 && bus.delayUs;
}

inline bool read(const Bus &bus, uint32_t offset, uint32_t &out)
{
    return bus.read32(bus.owner, offset, &out);
}

inline bool write(const Bus &bus, uint32_t offset, uint32_t value, Report &report)
{
    if (!allowedWrite(offset, value))
        return false;
    report.touched = true; // protect even if the adapter reports write failure
    return bus.write32(bus.owner, offset, value);
}

enum class WaitResult : uint8_t { Done, ReadFailure, Timeout };

inline WaitResult waitForRTC(const Bus &bus, uint32_t target,
                             Report &report)
{
    for (uint32_t elapsed = 0; elapsed < kTimeoutUs; elapsed += kPollStepUs) {
        uint32_t value = 0;
        if (!read(bus, AR9002Reset::kRTCStatus, value))
            return WaitResult::ReadFailure;
        ++report.polls;
        report.finalRTC = value;
        report.finalRead = true;
        // Poison values are not a valid intermediate RTC state. Abort
        // immediately rather than polling 10,000 times on a dead BAR.
        if (AR9002RXPreflight::suspicious(value))
            return WaitResult::ReadFailure;
        if (AR9002Reset::stateBits(value) == target)
            return WaitResult::Done;
        bus.delayUs(bus.owner, kPollStepUs);
    }
    return WaitResult::Timeout;
}

inline Result powerOn(const Bus &bus, Report &report)
{
    report = {};
    if (!ready(bus))
        return report.result = Result::InvalidBus;

    report.stage = Stage::InitialRTC;
    uint32_t status = 0;
    if (!read(bus, AR9002Reset::kRTCStatus, status))
        return report.result = Result::ReadFailure;
    report.initialRTC = status;
    report.initialRead = true;
    if (AR9002RXPreflight::suspicious(status))
        return report.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(status) == AR9002Reset::kRTCStatusOn)
        return report.result = Result::AlreadyAwake;
    if (AR9002Reset::stateBits(status) != AR9002Reset::kRTCStatusShutdown)
        return report.result = Result::NotShutdown;

    report.stage = Stage::ForceWake;
    if (!write(bus, AR9002Reset::kRTCForceWake,
               kWakeEnableAndInterrupt, report))
        return report.result = Result::WriteFailure;
    report.stage = Stage::HostAHB;
    if (!write(bus, AR9002Reset::kHostReset, kHostAHB, report))
        return report.result = Result::WriteFailure;
    report.stage = Stage::RTCAssert;
    if (!write(bus, AR9002Reset::kRTCReset, 0, report))
        return report.result = Result::WriteFailure;
    bus.delayUs(bus.owner, 2);
    report.stage = Stage::HostRelease;
    if (!write(bus, AR9002Reset::kHostReset, 0, report))
        return report.result = Result::WriteFailure;
    report.stage = Stage::RTCRelease;
    if (!write(bus, AR9002Reset::kRTCReset, 1, report))
        return report.result = Result::WriteFailure;

    report.stage = Stage::WaitAwake;
    const WaitResult waited = waitForRTC(bus, AR9002Reset::kRTCStatusOn, report);
    if (waited == WaitResult::ReadFailure)
        return report.result = Result::ReadFailure;
    if (waited == WaitResult::Timeout)
        return report.result = Result::WakeTimeout;
    report.stage = Stage::Complete;
    return report.result = Result::PoweredOn;
}

// Restore the initial shutdown state only when this driver attempted to
// change it. Equivalent to the relevant AR9002 full-sleep register sequence
// in Linux; do not call on a device already owned/initialized elsewhere.
inline Result shutdown(const Bus &bus, Report &report)
{
    report = {};
    if (!ready(bus))
        return report.result = Result::InvalidBus;
    report.stage = Stage::Shutdown;
    // Best effort: run every shutdown step even if an earlier write failed.
    const bool forceWakeOK = write(bus, AR9002Reset::kRTCForceWake,
                                   kWakeInterruptOnly, report);
    const bool hostOK = write(bus, AR9002Reset::kHostReset,
                              kHostAHB | kHostHostIF, report);
    const bool rtcOK = write(bus, AR9002Reset::kRTCReset, 0, report);
    bus.delayUs(bus.owner, 2);
    if (!forceWakeOK || !hostOK || !rtcOK)
        return report.result = Result::ShutdownFailure;
    const WaitResult waited = waitForRTC(bus, AR9002Reset::kRTCStatusShutdown, report);
    if (waited == WaitResult::ReadFailure)
        return report.result = Result::ShutdownFailure;
    if (waited == WaitResult::Timeout)
        return report.result = Result::ShutdownTimeout;
    return report.result = Result::ShutDown;
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::PoweredOn: return "rtc-on-reset-pending";
    case Result::AlreadyAwake: return "rtc-already-on";
    case Result::NotShutdown: return "rtc-state-ineligible";
    case Result::InvalidBus: return "bus-unavailable";
    case Result::ReadFailure: return "read-failed";
    case Result::WriteFailure: return "write-failed";
    case Result::WakeTimeout: return "rtc-wake-timeout";
    case Result::ShutDown: return "shutdown-restored";
    case Result::ShutdownFailure: return "shutdown-failed";
    case Result::ShutdownTimeout: return "shutdown-timeout";
    }
    return "unknown-power-result";
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::None: return "none";
    case Stage::InitialRTC: return "initial-rtc";
    case Stage::ForceWake: return "force-wake";
    case Stage::HostAHB: return "host-ahb";
    case Stage::RTCAssert: return "rtc-assert";
    case Stage::HostRelease: return "host-release";
    case Stage::RTCRelease: return "rtc-release";
    case Stage::WaitAwake: return "wait-awake";
    case Stage::Complete: return "complete";
    case Stage::Shutdown: return "shutdown";
    }
    return "unknown-stage";
}

} } // namespace Ath9k::AR9002PowerOn
