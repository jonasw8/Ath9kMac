#pragma once

#include "AR9287EEPROM.hpp"

// Read-only, portable decoder for the packed AR9287 EEPROM layout in Linux
// ath9k/eeprom.h. Values here describe board calibration data, NOT an RF
// configuration and NOT a regulatory authorization to transmit.
namespace Ath9k { namespace AR9287Calibration {

constexpr size_t kChains = 2;
constexpr size_t kPiers = 3;
constexpr size_t kSpurs = 5;
constexpr size_t kTargets = 3;
constexpr size_t kCtlRecords = 12;
constexpr size_t kCtlEdges = 4;
constexpr size_t kModalOffset = 96;             // 64-byte base + 32 customer
constexpr size_t kModalBytes = 99;
constexpr size_t kSpurOffset = kModalOffset + 79;
constexpr size_t kPierBinsOffset = kModalOffset + kModalBytes;
constexpr size_t kPierDataOffset = kPierBinsOffset + kPiers;
constexpr size_t kPierBytes = 40;                // open-loop union member
constexpr size_t kCCKOffset = kPierDataOffset + kChains * kPiers * kPierBytes;
constexpr size_t kOFDMOffset = kCCKOffset + kTargets * 5;
constexpr size_t kHT20Offset = kOFDMOffset + kTargets * 5;
constexpr size_t kHT40Offset = kHT20Offset + kTargets * 9;
constexpr size_t kCtlIndexOffset = kHT40Offset + kTargets * 9;
constexpr size_t kCtlDataOffset = kCtlIndexOffset + kCtlRecords;
constexpr size_t kCtlRecordBytes = kChains * kCtlEdges * 2;
constexpr size_t kReadableBytes = kCtlDataOffset + kCtlRecords * kCtlRecordBytes;

static_assert(kModalOffset == 96 && kSpurOffset == 175, "AR9287 modal offsets");
static_assert(kPierBinsOffset == 195 && kPierDataOffset == 198, "AR9287 calibration offsets");
static_assert(kCCKOffset == 438 && kOFDMOffset == 453, "AR9287 legacy targets");
static_assert(kHT20Offset == 468 && kHT40Offset == 495, "AR9287 HT targets");
static_assert(kCtlIndexOffset == 522 && kCtlDataOffset == 534, "AR9287 CTL offsets");
static_assert(kReadableBytes == AR9287EEPROM::kLayoutWords * 2,
              "Never inspect the truncated final EEPROM padding byte");

enum class DecodeStatus : uint8_t {
    OK,
    IncompleteImage,
    InvalidBaseHeader,
};

struct Target {
    uint8_t channelBin = 0;         // 2.4 GHz frequency bin, NOT IEEE channel
    uint8_t powerTwiceDb[8] = {};   // 4 legacy rates or 8 HT rates
};

struct Spur {
    uint16_t channel = 0;           // raw LE16 EEPROM value
    uint8_t rangeLow = 0;
    uint8_t rangeHigh = 0;
};

struct CtlEdge {
    uint8_t channelBin = 0;
    uint8_t control = 0;           // power bits + edge flag; not enforced yet
};

struct CtlRecord {
    uint8_t index = 0;
    CtlEdge edges[kChains][kCtlEdges] = {};
};

struct CalPier {
    // 40 bytes per (chain, frequency). Interpretation depends on open-loop:
    // open: pwrPdg[2][5], vpdPdg[2][5], pcdac[2][5], empty[2][5].
    // closed: pwrPdg[4][1], vpdPdg[4][1] (remaining union bytes unused).
    // Preserve raw data so no calibration precision is lost before PHY work.
    uint8_t raw[kPierBytes] = {};
};

struct Decoded {
    bool openLoop = false;
    uint16_t eepromMinor = 0;
    uint16_t regulatoryDomain[2] = {};
    uint16_t rfSilent = 0;
    uint8_t txMask = 0;
    uint8_t rxMask = 0;
    uint8_t opCapFlags = 0;
    int8_t powerTableOffsetDb = -5;
    int8_t temperatureSlope = 0;
    int8_t temperatureSlopePALOn = 0;
    uint8_t modalVersion = 0;
    uint8_t xpdGain = 0;
    uint8_t xpd = 0;
    uint8_t pdGainOverlap = 0;
    uint8_t ht40PowerIncForPdadc = 0;
    int8_t antennaGain[kChains] = {};
    int8_t noiseFloorThreshold[kChains] = {};
    uint32_t antennaControl[kChains] = {};
    uint32_t antennaControlCommon = 0;
    // Packed modal_eep_ar9287_header fields (Linux eeprom.h).
    // These are copied from the validated EEPROM, not applied to the PHY.
    uint8_t switchSettling = 0;
    uint8_t txRxAtten[kChains] = {};
    uint8_t rxTxMargin[kChains] = {};
    int8_t adcDesiredSize = 0;
    uint8_t txEndToXpaOff = 0;
    uint8_t txEndToRxOn = 0;
    uint8_t txFrameToXpaOn = 0;
    uint8_t thresh62 = 0;
    int8_t iqCalI[kChains] = {};
    int8_t iqCalQ[kChains] = {};
    uint8_t xpaBiasLevel = 0;
    uint8_t txFrameToDataStart = 0;
    uint8_t txFrameToPaOn = 0;
    uint8_t bswAtten[kChains] = {};
    uint8_t bswMargin[kChains] = {};
    uint8_t swSettleHT40 = 0;
    uint8_t db1 = 0;
    uint8_t db2 = 0;
    uint8_t obCCK = 0;
    uint8_t obPSK = 0;
    uint8_t obQAM = 0;
    uint8_t obPALOff = 0;
    Spur spurs[kSpurs] = {};
    uint8_t spurCount = 0;
    uint8_t pierBins[kPiers] = {};
    uint8_t pierCount = 0;
    CalPier calibration[kChains][kPiers] = {};
    Target cck[kTargets] = {};
    Target ofdm[kTargets] = {};
    Target ht20[kTargets] = {};
    Target ht40[kTargets] = {};
    uint8_t cckCount = 0;
    uint8_t ofdmCount = 0;
    uint8_t ht20Count = 0;
    uint8_t ht40Count = 0;
    CtlRecord ctl[kCtlRecords] = {};
    uint8_t ctlCount = 0;
};

inline uint8_t at(const uint16_t *words, size_t offset, bool wordSwap)
{
    return AR9287EEPROM::byteAt(words, offset, wordSwap);
}

inline uint32_t field32(const uint16_t *words, size_t offset,
                        bool wordSwap, bool bigEndian)
{
    const uint32_t a = at(words, offset, wordSwap);
    const uint32_t b = at(words, offset + 1, wordSwap);
    const uint32_t c = at(words, offset + 2, wordSwap);
    const uint32_t d = at(words, offset + 3, wordSwap);
    return bigEndian ? ((a << 24) | (b << 16) | (c << 8) | d)
                     : (a | (b << 8) | (c << 16) | (d << 24));
}

inline bool validBin(uint8_t bin)
{
    return bin != 0 && bin != 0xffU;
}

inline void readTargets(const uint16_t *words, size_t offset,
                        bool wordSwap, size_t rates,
                        Target (&out)[kTargets], uint8_t &validCount)
{
    const size_t stride = rates + 1;
    for (size_t i = 0; i < kTargets; ++i) {
        out[i].channelBin = at(words, offset + i * stride, wordSwap);
        if (validBin(out[i].channelBin))
            ++validCount;
        for (size_t j = 0; j < rates; ++j)
            out[i].powerTwiceDb[j] = at(words, offset + i * stride + 1 + j, wordSwap);
    }
}

inline DecodeStatus decode(const uint16_t *words, size_t wordCount,
                           bool wordSwap, Decoded &out)
{
    out = {};
    // Do not decode unverified arbitrary EEPROM data. The base parser checks
    // image bounds, checksum, board version, and MAC address.
    if (!words || wordCount != AR9287EEPROM::kLayoutWords)
        return DecodeStatus::IncompleteImage;
    AR9287EEPROM::BoardInfo board;
    if (AR9287EEPROM::parse(words, wordCount, wordSwap, board) !=
        AR9287EEPROM::ParseStatus::OK)
        return DecodeStatus::InvalidBaseHeader;
    if (board.lengthBytes < kReadableBytes)
        return DecodeStatus::IncompleteImage;

    const bool big = board.bigEndianFields;
    out.eepromMinor = board.versionMinor;
    out.txMask = board.txMask;
    out.rxMask = board.rxMask;
    out.opCapFlags = board.opCapFlags;
    out.regulatoryDomain[0] = board.regulatoryDomain[0];
    out.regulatoryDomain[1] = board.regulatoryDomain[1];
    out.rfSilent = AR9287EEPROM::field16(words,20,wordSwap,big);
    out.openLoop = at(words, 31, wordSwap) != 0;
    out.powerTableOffsetDb = static_cast<int8_t>(at(words, 32, wordSwap));
    if (board.versionMinor >= 2)
        out.temperatureSlope = static_cast<int8_t>(at(words, 33, wordSwap));
    if (board.versionMinor >= 3)
        out.temperatureSlopePALOn = static_cast<int8_t>(at(words, 34, wordSwap));
    out.modalVersion = at(words, kModalOffset + 42, wordSwap);
    out.xpdGain = at(words, kModalOffset + 26, wordSwap);
    out.xpd = at(words, kModalOffset + 27, wordSwap);
    out.pdGainOverlap = at(words, kModalOffset + 32, wordSwap);
    out.ht40PowerIncForPdadc = at(words, kModalOffset + 36, wordSwap);
    out.antennaControlCommon = field32(words, kModalOffset + 8, wordSwap, big);
    out.switchSettling = at(words, kModalOffset + 14, wordSwap);
    out.adcDesiredSize = static_cast<int8_t>(at(words, kModalOffset + 19, wordSwap));
    out.txEndToXpaOff = at(words, kModalOffset + 20, wordSwap);
    out.txEndToRxOn = at(words, kModalOffset + 21, wordSwap);
    out.txFrameToXpaOn = at(words, kModalOffset + 22, wordSwap);
    out.thresh62 = at(words, kModalOffset + 23, wordSwap);
    out.xpaBiasLevel = at(words, kModalOffset + 33, wordSwap);
    out.txFrameToDataStart = at(words, kModalOffset + 34, wordSwap);
    out.txFrameToPaOn = at(words, kModalOffset + 35, wordSwap);
    out.swSettleHT40 = at(words, kModalOffset + 41, wordSwap);
    out.db1 = at(words, kModalOffset + 43, wordSwap);
    out.db2 = at(words, kModalOffset + 44, wordSwap);
    out.obCCK = at(words, kModalOffset + 45, wordSwap);
    out.obPSK = at(words, kModalOffset + 46, wordSwap);
    out.obQAM = at(words, kModalOffset + 47, wordSwap);
    out.obPALOff = at(words, kModalOffset + 48, wordSwap);
    for (size_t chain = 0; chain < kChains; ++chain) {
        out.antennaControl[chain] = field32(words, kModalOffset + chain * 4, wordSwap, big);
        out.txRxAtten[chain] = at(words, kModalOffset + 15 + chain, wordSwap);
        out.rxTxMargin[chain] = at(words, kModalOffset + 17 + chain, wordSwap);
        out.iqCalI[chain] = static_cast<int8_t>(at(words, kModalOffset + 28 + chain, wordSwap));
        out.iqCalQ[chain] = static_cast<int8_t>(at(words, kModalOffset + 30 + chain, wordSwap));
        out.bswAtten[chain] = at(words, kModalOffset + 37 + chain, wordSwap);
        out.bswMargin[chain] = at(words, kModalOffset + 39 + chain, wordSwap);
        out.antennaGain[chain] = static_cast<int8_t>(at(words, kModalOffset + 12 + chain, wordSwap));
        out.noiseFloorThreshold[chain] = static_cast<int8_t>(at(words, kModalOffset + 24 + chain, wordSwap));
    }

    for (size_t i = 0; i < kSpurs; ++i) {
        const size_t offset = kSpurOffset + i * 4;
        out.spurs[i].channel = AR9287EEPROM::field16(words, offset, wordSwap, big);
        out.spurs[i].rangeLow = at(words, offset + 2, wordSwap);
        out.spurs[i].rangeHigh = at(words, offset + 3, wordSwap);
        if (out.spurs[i].channel != 0x8000U && out.spurs[i].channel != 0xffffU &&
            out.spurs[i].channel != 0)
            ++out.spurCount;
    }

    for (size_t pier = 0; pier < kPiers; ++pier) {
        out.pierBins[pier] = at(words, kPierBinsOffset + pier, wordSwap);
        if (validBin(out.pierBins[pier]))
            ++out.pierCount;
    }
    for (size_t chain = 0; chain < kChains; ++chain) {
        for (size_t pier = 0; pier < kPiers; ++pier) {
            const size_t offset = kPierDataOffset + (chain * kPiers + pier) * kPierBytes;
            for (size_t j = 0; j < kPierBytes; ++j)
                out.calibration[chain][pier].raw[j] = at(words, offset + j, wordSwap);
        }
    }

    readTargets(words, kCCKOffset, wordSwap, 4, out.cck, out.cckCount);
    readTargets(words, kOFDMOffset, wordSwap, 4, out.ofdm, out.ofdmCount);
    readTargets(words, kHT20Offset, wordSwap, 8, out.ht20, out.ht20Count);
    readTargets(words, kHT40Offset, wordSwap, 8, out.ht40, out.ht40Count);

    for (size_t i = 0; i < kCtlRecords; ++i) {
        out.ctl[i].index = at(words, kCtlIndexOffset + i, wordSwap);
        if (out.ctl[i].index && out.ctlCount == i)
            ++out.ctlCount; // Linux terminates the CTL list at first zero
        for (size_t chain = 0; chain < kChains; ++chain) {
            for (size_t edge = 0; edge < kCtlEdges; ++edge) {
                const size_t offset = kCtlDataOffset + i * kCtlRecordBytes +
                                      (chain * kCtlEdges + edge) * 2;
                out.ctl[i].edges[chain][edge].channelBin = at(words, offset, wordSwap);
                out.ctl[i].edges[chain][edge].control = at(words, offset + 1, wordSwap);
            }
        }
    }

    return DecodeStatus::OK;
}

inline const char *decodeStatusName(DecodeStatus status)
{
    switch (status) {
    case DecodeStatus::OK: return "decoded-read-only";
    case DecodeStatus::IncompleteImage: return "incomplete-image";
    case DecodeStatus::InvalidBaseHeader: return "invalid-base-header";
    }
    return "unknown-decode-error";
}

} } // namespace Ath9k::AR9287Calibration
