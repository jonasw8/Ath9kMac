#pragma once
#include "AR9287BoardValues.hpp"
#include "../../RX/AR9002RXPreflight.hpp"
#include <stdint.h>
#include <stddef.h>

// Real masked-RMW operation for DIGITAL modal fields only, extracted from
// Linux ath9k_hw_ar9287_set_board_values(). Portable host test harness.
// Not connected to macOS MMIO until analog RF and full reset are supported.
namespace Ath9k { namespace AR9287BoardExecutor {
struct Bus {
    void *ctx = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*write32)(void *, uint32_t, uint32_t) = nullptr;
};
struct Preconditions {
    bool eepromValid = false;
    bool iniAndChannelSet = false;
    bool analogProcedureReady = false;
    bool txMuted = false;
    bool busMasterDisabled = false;
    bool explicitlyAuthorized = false;
};
enum class Result : uint8_t {
    Blocked, InvalidPlan, InvalidBus, ReadFailure,
    InvalidReadback, WriteFailure, DigitalOnlyWritten
};
struct Report {
    size_t digitalWrites = 0;
    size_t failedIndex = 0;
    bool stateUncertain = false;
    Result result = Result::Blocked;
};
inline Result runDigital(const AR9287BoardValues::Plan &plan, const Bus &bus,
                         const Preconditions &pre, Report &out) {
    out = Report();
    if (!pre.eepromValid || !pre.iniAndChannelSet ||
        !pre.analogProcedureReady || !pre.txMuted ||
        !pre.busMasterDisabled || !pre.explicitlyAuthorized)
        return out.result;
    if (!bus.ctx || !bus.read32 || !bus.write32)
        return out.result = Result::InvalidBus;
    if (!plan.count || plan.count > AR9287BoardValues::kMaximumWrites ||
        !plan.analogRF2G3Pending || !plan.calibrationPending ||
        !plan.txPowerPending)
        return out.result = Result::InvalidPlan;
    for (size_t i = 0; i < plan.count; ++i) {
        const auto &op = plan.entries[i];
        out.failedIndex = i;
        if ((op.offset & 3U) || op.mask == 0)
            return out.result = Result::InvalidPlan;
        uint32_t oldValue = 0;
        if (!bus.read32(bus.ctx, op.offset, &oldValue)) {
            out.stateUncertain = out.digitalWrites != 0;
            return out.result = Result::ReadFailure;
        }
        if (AR9002RXPreflight::suspicious(oldValue)) {
            out.stateUncertain = out.digitalWrites != 0;
            return out.result = Result::InvalidReadback;
        }
        const uint32_t updated = AR9287BoardValues::apply(oldValue, op);
        // We do not trust a digital MMIO readback as an inverse analog write.
        if (!bus.write32(bus.ctx, op.offset, updated)) {
            out.stateUncertain = true;
            return out.result = Result::WriteFailure;
        }
        ++out.digitalWrites;
    }
    // Deliberately not 'RF complete': analog, TXPower, OLC remain pending.
    return out.result = Result::DigitalOnlyWritten;
}
inline const char *name(Result r) {
    switch (r) {
    case Result::Blocked: return "blocked-prerequisites";
    case Result::InvalidPlan: return "invalid-plan";
    case Result::InvalidBus: return "invalid-bus";
    case Result::ReadFailure: return "read-failed";
    case Result::InvalidReadback: return "poisoned-readback";
    case Result::WriteFailure: return "write-failed-hardware-state-uncertain";
    case Result::DigitalOnlyWritten: return "board-digital-only-analog-still-pending";
    }
    return "unknown";
}
} }
