#pragma once

#include "../../Common/ReadOnlyMMIO.hpp"
#include "../../Common/SiliconRevision.hpp"
#include <stddef.h>
#include <stdint.h>

// AR9287 mode-table staging (no writes). Source: Linux ath9k
// ar9002_initvals.h, ar9287Modes_9287_1_1; table selected in ar9002_hw.c,
// 2G/HT20 column (index 4) selected in ar5008_phy.c. Data originally
// distributed with the permissive Atheros/ath9k license; see LICENSE-ATH9K.
// This is only ONE of the required tables: common, RX gain, TX gain,
// CCK FIR, overrides, channel and RF calibration are NOT applied here.
namespace Ath9k { namespace AR9287PHYPlan {

struct ModeRow {
    uint32_t registerOffset;
    uint32_t ht20Value;
    uint32_t ht40Value;
};

// Explicitly retain two 2G columns; never silently use the 5G columns.
constexpr ModeRow kModeRows[] = {
    {0x1030, 0x00000160, 0x000002c0},
    {0x1070, 0x0000018c, 0x00000318},
    {0x10b0, 0x00003e38, 0x00007c70},
    {0x10f0, 0x00000000, 0x00000000},
    {0x8014, 0x08400b00, 0x10801600},
    {0x801c, 0x12e0002b, 0x12e00057},
    {0x8120, 0x08f04810, 0x08f04810},
    {0x81d0, 0x0000320a, 0x0000320a},
    {0x8318, 0x00003440, 0x00006880},
    {0x9804, 0x00000300, 0x000003c4},
    {0x9820, 0x02020200, 0x02020200},
    {0x9824, 0x01000e0e, 0x01000e0e},
    {0x9828, 0x3a020001, 0x3a020001},
    {0x9834, 0x00000e0e, 0x00000e0e},
    {0x9838, 0x00000007, 0x00000007},
    {0x9840, 0x206a012e, 0x206a012e},
    {0x9844, 0x037216a0, 0x037216a0},
    {0x9850, 0x6c4000e2, 0x6d4000e2},
    {0x9858, 0x7ec84d2e, 0x7ec84d2e},
    {0x985c, 0x31395d5e, 0x3139605e},
    {0x9860, 0x00058d20, 0x00058d20},
    {0x9864, 0x0001ce00, 0x0001ce00},
    {0x9868, 0x5ac640d0, 0x5ac640d0},
    {0x986c, 0x06903881, 0x06903881},
    {0x9914, 0x00000898, 0x00001130},
    {0x9918, 0x0000000b, 0x00000016},
    {0x9924, 0xd00a8a0d, 0xd00a8a0d},
    {0x9944, 0xefbc1010, 0xefbc1010},
    {0x9960, 0x00000010, 0x00000010},
    {0xa960, 0x00000010, 0x00000010},
    {0x9964, 0x00000210, 0x00000210},
    {0xc968, 0x000003ce, 0x000003ce},
    {0x99b8, 0x0000001c, 0x0000001c},
    {0x99bc, 0x00000c00, 0x00000c00},
    {0x99c0, 0x05eea6d4, 0x05eea6d4},
    {0xa204, 0x00000444, 0x00000444},
    {0xa20c, 0x00000000, 0x00000000},
    {0xb20c, 0x00000000, 0x00000000},
    {0xa21c, 0x1883800a, 0x1883800a},
    {0xa230, 0x00000108, 0x00000210},
    {0xa250, 0x0004a000, 0x0004a000},
    {0xa358, 0x7999aa0e, 0x7999aa0e},
    {0xa3d8, 0x00000000, 0x00000000},
};

constexpr size_t kModeRowCount = sizeof(kModeRows) / sizeof(kModeRows[0]);
constexpr uint8_t kLinux2GHT20Column = 4;
constexpr uint8_t kLinux2GHT40Column = 3;
constexpr uint32_t kBARBytesMin = 65536;

// The correct AR9287 default 2.4-GHz CCK FIR profile for channels other
// than Japan-only 2484 MHz. Retained as a plan, not programmed.
constexpr ModeRow kNormalCCKFIR[] = {
    {0xa1f4, 0x00fffeff, 0x00fffeff},
    {0xa1f8, 0x00f5f9ff, 0x00f5f9ff},
    {0xa1fc, 0xb79f6427, 0xb79f6427},
};

// Read-only probe offsets drawn from the mode table. Do not probe analog
// shift-register addresses (0x7800...), or write any MAC/PHY register.
constexpr uint32_t kProbeOffsets[] = {
    0x9804, 0x9820, 0x9824, 0x9838, 0x9840, 0xa204,
};
constexpr size_t kProbeCount = sizeof(kProbeOffsets) / sizeof(kProbeOffsets[0]);

constexpr bool isSupportedRevision(const SiliconRevision &srev)
{
    return isAR9287(srev) && srev.macRevision >= 1;
}

constexpr bool hasValidChains(uint8_t txMask, uint8_t rxMask)
{
    return txMask != 0 && rxMask != 0 && (txMask & ~0x03U) == 0 &&
           (rxMask & ~0x03U) == 0;
}

constexpr bool validateModeRows()
{
    for (size_t i = 0; i < kModeRowCount; ++i) {
        if ((kModeRows[i].registerOffset & 3U) ||
            !ReadOnlyMMIO::valid32(kBARBytesMin, kModeRows[i].registerOffset))
            return false;
    }
    return true;
}
static_assert(kModeRowCount == 43, "Unexpected AR9287 Linux mode row count");
static_assert(validateModeRows(), "AR9287 mode table contains invalid MMIO offsets");

inline uint32_t modeFingerprint()
{
    // FNV-1a of register address and selected 2G/HT20 value; compact
    // diagnostic identity for later table import comparisons.
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < kModeRowCount; ++i) {
        hash = (hash ^ kModeRows[i].registerOffset) * 16777619U;
        hash = (hash ^ kModeRows[i].ht20Value) * 16777619U;
    }
    return hash;
}

enum class Result : uint8_t {
    Inspected, UnsupportedSilicon, InvalidChains, UnverifiedPLL,
    WindowTooSmall, Unreadable, Unresponsive,
};

struct Report {
    Result result = Result::Unreadable;
    uint8_t txMask = 0;
    uint8_t rxMask = 0;
    uint32_t probeValues[kProbeCount] = {};
    uint32_t readCount = 0;
    uint32_t matchingHT20 = 0;
};

inline Result inspect(const ReadOnlyMMIO &mmio, const SiliconRevision &silicon,
                      bool pllVerified, uint8_t txMask, uint8_t rxMask,
                      uint64_t barLength, Report &out)
{
    out = {};
    out.txMask = txMask;
    out.rxMask = rxMask;
    if (!isSupportedRevision(silicon))
        return out.result = Result::UnsupportedSilicon;
    if (!hasValidChains(txMask, rxMask))
        return out.result = Result::InvalidChains;
    if (!pllVerified)
        return out.result = Result::UnverifiedPLL;
    if (barLength < kBARBytesMin)
        return out.result = Result::WindowTooSmall;

    for (size_t i = 0; i < kProbeCount; ++i) {
        const uint32_t offset = kProbeOffsets[i];
        if (!mmio.read32(offset, out.probeValues[i]))
            return out.result = Result::Unreadable;
        if (out.probeValues[i] == 0xffffffffU)
            return out.result = Result::Unresponsive;
        ++out.readCount;
        for (size_t row = 0; row < kModeRowCount; ++row) {
            if (kModeRows[row].registerOffset == offset &&
                kModeRows[row].ht20Value == out.probeValues[i]) {
                ++out.matchingHT20;
                break;
            }
        }
    }
    return out.result = Result::Inspected;
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::Inspected: return "phy-ini-preflight-read-only";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::InvalidChains: return "invalid-eeprom-chain-masks";
    case Result::UnverifiedPLL: return "pll-not-verified";
    case Result::WindowTooSmall: return "bar0-too-small";
    case Result::Unreadable: return "phy-register-read-failed";
    case Result::Unresponsive: return "phy-registers-unresponsive";
    }
    return "unknown-phy-status";
}

} } // namespace Ath9k::AR9287PHYPlan
