#pragma once
#include "../../EEPROM/AR9287Calibration.hpp"
#include "AR9287OLCPlan.hpp"
#include <stdint.h>
#include <stddef.h>

// Exact AR9287 masks/offsets from Linux ath9k/reg.h, populated from
// ath9k_hw_ar9287_set_board_values() and ar9002_olc_init().
// The original Linux code uses ath9k_hw_analog_shift_regwrite() with a
// mandatory delay: values below are NOT regular, freely reversible MMIO.
// No actual register write is made in this header.
namespace Ath9k { namespace AR9287AnalogPlan {
constexpr uint32_t kRF2G3Chain0 = 0x7808U;
constexpr uint32_t kRF2G3Chain1 = 0x785cU;
constexpr uint32_t kTop2 = 0x78b4U;
constexpr uint32_t kTXPC0 = 0x7898U;
constexpr uint32_t kRF2G3Mask = 0xffffc000U;
constexpr uint32_t kTop2BiasMask = 0xc0000000U;
constexpr uint32_t kTXPCModeMask = 0x0000c000U;
constexpr uint32_t kAnalogDelayUs = 100U;
constexpr uint32_t kMaxWrites = 4;
struct Operation {
    uint32_t offset = 0;
    uint32_t mask = 0;
    uint32_t bits = 0;
};
struct Plan {
    Operation entries[kMaxWrites] = {};
    uint32_t count = 0;
    bool fullyApplicableToHardware = false;
};
constexpr uint32_t field(uint32_t value, unsigned shift, uint32_t mask) {
    return (value << shift) & mask;
}
constexpr uint32_t apply(uint32_t original, Operation op) {
    return (original & ~op.mask) | (op.bits & op.mask);
}
inline bool prepare(const AR9287Calibration::Decoded &b, bool olcSupported,
                    Plan &out) {
    out = Plan();
    if (!b.pierCount || !b.ctlCount || (b.openLoop && !olcSupported) ||
        b.db1 > 7 || b.db2 > 7 || b.obCCK > 7 || b.obPSK > 7 ||
        b.obQAM > 7 || b.obPALOff > 7 || b.xpaBiasLevel > 3)
        return false;
    const uint32_t bits =
        field(b.db1, 29, 0xe0000000U) |
        field(b.db2, 26, 0x1c000000U) |
        field(b.obCCK, 23, 0x03800000U) |
        field(b.obPSK, 20, 0x00700000U) |
        field(b.obQAM, 17, 0x000e0000U) |
        field(b.obPALOff, 14, 0x0001c000U);
    out.entries[0] = {kRF2G3Chain0, kRF2G3Mask, bits};
    out.entries[1] = {kRF2G3Chain1, kRF2G3Mask, bits};
    out.entries[2] = {kTop2, kTop2BiasMask,
                      field(b.xpaBiasLevel, 30, kTop2BiasMask)};
    out.count = 3;
    // AR9287 OLC temperature-sense mode (Linux ar9002_olc_init).
    if(b.openLoop)out.entries[out.count++] = {kTXPC0, kTXPCModeMask, 2U << 14};
    return true;
}
// Simulated analog shift executor; not connected to PCI MMIO. Reusing this
// function physically requires radio reset, verified power, timeout, and an
// explicit recovery strategy on any failed write.
struct Bus {
    void *ctx = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*analogShiftWrite)(void *, uint32_t, uint32_t) = nullptr;
    void (*delayUs)(void *, uint32_t) = nullptr;
};
struct Report { uint32_t written = 0; bool uncertain = false; };
inline bool runHostModel(const Plan &p, const Bus &bus, bool fullRFReady,
                         Report &out) {
    out = Report();
    if (!fullRFReady || p.count < 3 || p.count > kMaxWrites || !bus.ctx ||
        !bus.read32 || !bus.analogShiftWrite || !bus.delayUs)
        return false;
    for (uint32_t i = 0; i < p.count; ++i) {
        const Operation op = p.entries[i];
        uint32_t old = 0;
        if (!bus.read32(bus.ctx, op.offset, &old) ||
            old == 0xdeadbeefU || old == 0xffffffffU) {
            out.uncertain = out.written != 0;
            return false;
        }
        if (!bus.analogShiftWrite(bus.ctx, op.offset, apply(old, op))) {
            out.uncertain = true;
            return false;
        }
        ++out.written;
        bus.delayUs(bus.ctx, kAnalogDelayUs);
    }
    return true;
}
static_assert(kRF2G3Mask == (0xe0000000U | 0x1c000000U | 0x03800000U |
                              0x00700000U | 0x000e0000U | 0x0001c000U),
              "Linux AR9287 RF2G3 register mask");
} }
