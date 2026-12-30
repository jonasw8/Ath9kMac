#pragma once
#include <stdint.h>

// Linux ath9k/ar9002_phy.c ar9002_olc_init() AR9287 branch.  The analog
// operation is NOT an ordinary MMIO register write; it must go through the
// Atheros analog shift protocol.  This is a data-only plan for later bringup.
namespace Ath9k { namespace AR9287OLCPlan {
constexpr uint32_t kPowerControl9 = 0xa27cU;
constexpr uint32_t kDCRemoval = 0x80000000U;
constexpr uint32_t kAnalogTXPC0 = 0x7898U;
constexpr uint32_t kTXPCModeMask = 0x0000c000U;
constexpr unsigned kTXPCModeShift = 14;
constexpr uint32_t kTemperatureSenseMode = 2;
constexpr uint32_t kDelayUs = 100;

struct Plan {
    bool digitalDCRemovalRequired = false;
    bool analogShiftRequired = false;
    bool calibrationFinished = false;
    bool mmioAuthorized = false;
    uint32_t digitalOffset = kPowerControl9;
    uint32_t digitalSetBits = kDCRemoval;
    uint32_t analogOffset = kAnalogTXPC0;
    uint32_t analogMask = kTXPCModeMask;
    uint32_t analogValue = kTemperatureSenseMode << kTXPCModeShift;
    uint32_t delayUs = kDelayUs;
};
inline bool prepare(bool isAR9287, bool revisionSupportsOLC, Plan &out) {
    out = Plan();
    if (!isAR9287 || !revisionSupportsOLC) return false;
    out.digitalDCRemovalRequired = true;
    out.analogShiftRequired = true;
    return true;
}
static_assert((kTemperatureSenseMode << kTXPCModeShift) == 0x8000,
              "AR9287 analog TXPC temperature-sense mode");
} } // namespace Ath9k::AR9287OLCPlan
