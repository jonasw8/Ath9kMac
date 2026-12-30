#pragma once
#include "../../EEPROM/AR9287Calibration.hpp"
#include <stdint.h>
#include <stddef.h>

// Port of the DIGITAL register-value preparation in Linux ath9k
// ath9k_hw_ar9287_set_board_values(), eeprom_9287.c.
// Analog shift registers (RF2G3 ch0/ch1/TOP2) are deliberately NOT emitted:
// they require a separate analog access protocol and a complete RF reset.
// No function in this file does MMIO or authorizes transmission.
namespace Ath9k { namespace AR9287BoardValues {

enum class Kind : uint8_t { Direct, Masked };
struct Write {
    uint32_t offset = 0;
    uint32_t mask = 0;
    uint32_t field = 0;
    Kind kind = Kind::Masked;
};
constexpr size_t kMaximumWrites = 22;
struct Plan {
    Write entries[kMaximumWrites] = {};
    size_t count = 0;
    bool analogRF2G3Pending = true;
    bool analogTOP2Pending = true;
    bool txPowerPending = true;
    bool calibrationPending = true;
    bool mmioAuthorized = false;
};
enum class Result : uint8_t { OK, InvalidInput, InvalidModalField, Overflow };

// Shift a signed 8-bit EEPROM field as unsigned two's complement, exactly
// preserving its low bits, as done by Linux SM(field, regmask).
constexpr uint32_t field(uint32_t raw, uint32_t mask, unsigned shift) {
    return (raw << shift) & mask;
}
constexpr uint32_t apply(uint32_t original, const Write &op) {
    return (original & ~op.mask) | (op.field & op.mask);
}
inline bool add(Plan &p, uint32_t off, uint32_t mask, uint32_t val,
                Kind kind = Kind::Masked) {
    if (p.count == kMaximumWrites) return false;
    p.entries[p.count++] = {off, mask, val & mask, kind};
    return true;
}
inline Result prepare(const AR9287Calibration::Decoded &b, Plan &p,bool wide=false) {
    p = Plan();
    if (b.pierCount == 0 || b.ctlCount == 0 ||
        b.cckCount == 0 || b.ofdmCount == 0 || b.ht20Count == 0)
        return Result::InvalidInput;
    if (b.switchSettling > 127 || (wide&&b.swSettleHT40>127) ||
        b.bswMargin[0] > 31 || b.bswMargin[1] > 31 ||
        b.bswAtten[0] > 63 || b.bswAtten[1] > 63 ||
        b.txRxAtten[0] > 127 || b.txRxAtten[1] > 127 ||
        b.rxTxMargin[0] > 127 || b.rxTxMargin[1] > 127)
        return Result::InvalidModalField;
    // antCtrlCommon and per-chain switches; Linux AR_PHY_SWITCH_COM/CHAIN.
    if (!add(p, 0x9964, 0xffffffffU, b.antennaControlCommon, Kind::Direct))
        return Result::Overflow;
    for (unsigned ch = 0; ch < 2; ++ch) {
        const uint32_t chain = ch * 0x1000U;
        if (!add(p, 0x9960 + chain, 0xffffffffU, b.antennaControl[ch], Kind::Direct) ||
            !add(p, 0x9920 + chain, 0x000007ffU,
                 field(static_cast<uint8_t>(b.iqCalI[ch]), 0x7e0, 5) |
                 field(static_cast<uint8_t>(b.iqCalQ[ch]), 0x1f, 0)) ||
            !add(p, 0xa20c + chain, 0x0001f03fU,
                 field(b.bswMargin[ch], 0x0001f000U, 12) |
                 field(b.bswAtten[ch], 0x0000003fU, 0)) ||
            !add(p, 0x9848 + chain, 0x001fff80U,
                 field(b.txRxAtten[ch], 0x00003f80U, 7) |
                 field(b.rxTxMargin[ch], 0x001fc000U, 14)))
            return Result::Overflow;
    }
    if (!add(p, 0x9844, 0x00003f80U, field(wide?b.swSettleHT40:b.switchSettling, 0x00003f80U, 7)) ||
        !add(p, 0x9850, 0x000000ffU, static_cast<uint8_t>(b.adcDesiredSize)) ||
        !add(p, 0x9834, 0xffffffffU,
             (uint32_t(b.txEndToXpaOff) << 24) |
             (uint32_t(b.txEndToXpaOff) << 16) |
             (uint32_t(b.txFrameToXpaOn) << 8) |
             uint32_t(b.txFrameToXpaOn), Kind::Direct) ||
        !add(p, 0x9828, 0x00ff0000U, uint32_t(b.txEndToRxOn) << 16) ||
        !add(p, 0x9864, 0x000ff000U, uint32_t(b.thresh62) << 12) ||
        !add(p, 0x99b8, 0x000000ffU, b.thresh62) ||
        !add(p, 0x9824, 0x0000ffffU,
             uint32_t(b.txFrameToDataStart) | (uint32_t(b.txFrameToPaOn) << 8)))
        return Result::Overflow;
    return Result::OK;
}

static_assert(field(0xff, 0x7e0, 5) == 0x7e0, "signed IQ field mask");
static_assert(apply(0xffffffffU, {0x9848, 0x00003f80U, 0, Kind::Masked}) ==
              0xffffc07fU, "masked RMW preservation");
} } // namespace Ath9k::AR9287BoardValues
