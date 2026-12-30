#pragma once
#include "AR9002CalibrationPlan.hpp"
#include "../../RX/AR9002RXPreflight.hpp"
#include <stdint.h>

// Executable portable port of the AGC offset-calibration subset of Linux
// ar9002_hw_init_cal().  This does NOT implement PA/NF/IQ, nor does an AGC
// completed result prove the PHY is operational. No caller in the kext is
// authorized to execute it until the complete RF/board sequence is ported.
namespace Ath9k { namespace AR9002AGCExecutor {
using namespace AR9002CalibrationPlan;
constexpr uint32_t kPollingIntervalUs = 10;
struct Bus {
    void *ctx = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*write32)(void *, uint32_t, uint32_t) = nullptr;
    void (*delayUs)(void *, uint32_t) = nullptr;
};
struct Preconditions {
    bool fullRFAndBoard = false;
    bool synthAndPHYConfigured = false;
    bool txMuted = false;
    bool busMasterDisabled = false;
    bool userAuthorized = false;
};
enum class Result : uint8_t {
    Blocked, InvalidBus, InvalidReadback, WriteFailure,
    ReadFailure, TimeoutNeedsReset, AGCCompleteOnly
};
struct Report {
    Result result = Result::Blocked;
    uint32_t polls = 0;
    uint32_t original = 0;
    uint32_t finalValue = 0;
    bool wrote = false;
    bool filterBitClearAttempted = false;
    bool requiresHardwareReset = false;
};
inline Result run(const Bus &bus, const Preconditions &pre, Report &report) {
    report = Report();
    if (!pre.fullRFAndBoard || !pre.synthAndPHYConfigured ||
        !pre.txMuted || !pre.busMasterDisabled || !pre.userAuthorized)
        return report.result;
    if (!bus.ctx || !bus.read32 || !bus.write32 || !bus.delayUs)
        return report.result = Result::InvalidBus;
    uint32_t value = 0;
    if (!bus.read32(bus.ctx, kAGCControl, &value))
        return report.result = Result::ReadFailure;
    if (AR9002RXPreflight::suspicious(value))
        return report.result = Result::InvalidReadback;
    report.original = value;
    report.wrote = true;
    if (!bus.write32(bus.ctx, kAGCControl, agcStartValue(value))) {
        report.requiresHardwareReset = true;
        return report.result = Result::WriteFailure;
    }
    // Linux AH_WAIT_TIMEOUT is 100 ms.  Never claim success on a poisoned
    // read, and never restore a stale analog register snapshot blindly.
    bool finished = false;
    for (uint32_t elapsed = 0; elapsed < kAGCPollTimeoutUs;
         elapsed += kPollingIntervalUs) {
        if (!bus.read32(bus.ctx, kAGCControl, &value)) {
            report.requiresHardwareReset = true;
            return report.result = Result::ReadFailure;
        }
        ++report.polls;
        if (AR9002RXPreflight::suspicious(value)) {
            report.requiresHardwareReset = true;
            return report.result = Result::InvalidReadback;
        }
        report.finalValue = value;
        if (agcComplete(value)) { finished = true; break; }
        bus.delayUs(bus.ctx, kPollingIntervalUs);
    }
    if (!finished) {
        report.requiresHardwareReset = true;
        return report.result = Result::TimeoutNeedsReset;
    }
    // AR9287 1.1+ clears the temporary filter-calibration bit after AGC.
    report.filterBitClearAttempted = true;
    if (!bus.write32(bus.ctx, kAGCControl, value & ~kAGCFilterCal)) {
        report.requiresHardwareReset = true;
        return report.result = Result::WriteFailure;
    }
    return report.result = Result::AGCCompleteOnly;
}
inline const char *name(Result r) {
    switch (r) {
    case Result::Blocked: return "blocked-prerequisites";
    case Result::InvalidBus: return "invalid-bus";
    case Result::InvalidReadback: return "mmio-poison-read";
    case Result::WriteFailure: return "write-failure-needs-reset";
    case Result::ReadFailure: return "read-failure";
    case Result::TimeoutNeedsReset: return "agc-timeout-needs-reset";
    case Result::AGCCompleteOnly: return "agc-only-done-pa-nf-iq-pending";
    }
    return "unknown";
}
} }
