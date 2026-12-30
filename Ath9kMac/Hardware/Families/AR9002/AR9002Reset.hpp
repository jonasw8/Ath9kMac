#pragma once

#include "../../Common/ReadOnlyMMIO.hpp"
#include "../../Common/SiliconRevision.hpp"

#include <stddef.h>
#include <stdint.h>

namespace Ath9k { namespace AR9002Reset {

// Fixed PCIe register offsets for AR9002/AR9287, derived from Linux
// ath9k/reg.h. These are intentionally not the AR9100 SoC RTC offsets.
constexpr uint32_t kHostReset = 0x4000;      // AR_RC
constexpr uint32_t kRTCResetControl = 0x7000; // AR_RTC_RC
constexpr uint32_t kRTCPLLControl = 0x7014;  // AR_RTC_PLL_CONTROL
constexpr uint32_t kRTCReset = 0x7040;       // AR_RTC_RESET
constexpr uint32_t kRTCStatus = 0x7044;      // AR_RTC_STATUS
constexpr uint32_t kRTCForceWake = 0x704c;   // AR_RTC_FORCE_WAKE

constexpr uint32_t kRTCStatusMask = 0x0f;
constexpr uint32_t kRTCStatusShutdown = 0x01;
constexpr uint32_t kRTCStatusOn = 0x02;
constexpr uint32_t kRTCStatusSleep = 0x04;
constexpr uint32_t kRTCStatusWakeup = 0x08;
constexpr uint32_t kRTCResetMask = 0x03;

// Linux ath9k/ar9002_phy.c: default 2.4 GHz, 20 MHz, no half/quarter rate.
// Compute only. PLL writes require the complete reset/init sequence and a
// verified channel/regulatory configuration in a later milestone.
constexpr uint32_t kPll2G20 = (5U << 10) | 0x2cU;
static_assert(kPll2G20 == 0x142c, "AR9002 2.4GHz PLL calculation changed");

enum class Operation : uint8_t { WriteRegister, DelayUs, WaitMasked };

struct PlannedStep {
    Operation operation;
    uint32_t registerOffset;
    uint32_t value;
    uint32_t mask;
    uint32_t timeoutUs;
};

// Documentation/host-testable plan, NOT executed by Ath9kMac 0.0.8.
// This models the warm MAC reset branch for PCIe AR9002 in Linux hw.c.
// The full operational reset will additionally require power, PCIe,
// initialization-table, interrupt and sleep/wake lifecycle handling.
constexpr PlannedStep kWarmMacResetPlan[] = {
    {Operation::WriteRegister, kRTCForceWake, 0x03, 0, 0},
    {Operation::WriteRegister, kHostReset, 0x01, 0, 0},
    {Operation::WriteRegister, kRTCResetControl, 0x01, 0, 0},
    {Operation::DelayUs, 0, 0, 0, 100},
    {Operation::WriteRegister, kRTCResetControl, 0x00, 0, 0},
    {Operation::WaitMasked, kRTCResetControl, 0x00, kRTCResetMask, 1000},
    {Operation::WriteRegister, kHostReset, 0x00, 0, 0},
};
constexpr size_t kWarmMacResetStepCount =
    sizeof(kWarmMacResetPlan) / sizeof(kWarmMacResetPlan[0]);

enum class SurveyStatus : uint8_t {
    RTCAwake,
    RTCNotAwake,
    ResetActive,
    UnsupportedSilicon,
    ReadUnavailable,
    Unresponsive,
};

struct Survey {
    uint32_t rtcStatus = 0;
    uint32_t resetControl = 0;
    uint32_t pllControl = 0;
    uint32_t rtcReset = 0;
    uint32_t forceWake = 0;
    uint32_t hostReset = 0;
    bool statusRead = false;
    bool registersRead = false;
    bool pllMatchesDefault2G = false;
};

inline uint32_t stateBits(uint32_t raw)
{
    return raw & kRTCStatusMask;
}

inline const char *rtcStateName(uint32_t raw)
{
    switch (stateBits(raw)) {
    case kRTCStatusShutdown: return "shutdown";
    case kRTCStatusOn: return "on";
    case kRTCStatusSleep: return "sleep";
    case kRTCStatusWakeup: return "wakeup";
    default: return "unknown";
    }
}

inline SurveyStatus inspect(const ReadOnlyMMIO &mmio,
                            const SiliconRevision &silicon,
                            Survey &out)
{
    out = {};
    if (!isAR9287(silicon))
        return SurveyStatus::UnsupportedSilicon;

    // Only RTC_STATUS is consulted while the device may be asleep. Do not
    // force-wake, reset, or probe PHY registers in an unknown power state.
    if (!mmio.read32(kRTCStatus, out.rtcStatus))
        return SurveyStatus::ReadUnavailable;
    out.statusRead = true;
    if (out.rtcStatus == 0xffffffffU)
        return SurveyStatus::Unresponsive;
    if (stateBits(out.rtcStatus) != kRTCStatusOn)
        return SurveyStatus::RTCNotAwake;

    if (!mmio.read32(kRTCResetControl, out.resetControl) ||
        !mmio.read32(kRTCReset, out.rtcReset) ||
        !mmio.read32(kRTCForceWake, out.forceWake) ||
        !mmio.read32(kHostReset, out.hostReset) ||
        !mmio.read32(kRTCPLLControl, out.pllControl))
        return SurveyStatus::ReadUnavailable;
    if (out.resetControl == 0xffffffffU || out.rtcReset == 0xffffffffU ||
        out.forceWake == 0xffffffffU || out.hostReset == 0xffffffffU ||
        out.pllControl == 0xffffffffU)
        return SurveyStatus::Unresponsive;
    out.registersRead = true;
    out.pllMatchesDefault2G = out.pllControl == kPll2G20;
    if (out.resetControl & kRTCResetMask)
        return SurveyStatus::ResetActive;
    return SurveyStatus::RTCAwake;
}

inline const char *surveyStatusName(SurveyStatus status)
{
    switch (status) {
    case SurveyStatus::RTCAwake: return "rtc-awake-read-only";
    case SurveyStatus::RTCNotAwake: return "rtc-not-awake";
    case SurveyStatus::ResetActive: return "reset-active";
    case SurveyStatus::UnsupportedSilicon: return "unsupported-silicon";
    case SurveyStatus::ReadUnavailable: return "register-read-unavailable";
    case SurveyStatus::Unresponsive: return "registers-unresponsive";
    }
    return "unknown-survey-error";
}

} } // namespace Ath9k::AR9002Reset
