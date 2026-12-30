#pragma once

#include "AR9287PHYPlan.hpp"

// Read-only 2.4 GHz channel/synthesizer planning for AR9287 1.1+.
// Formula and register layout: Linux ath9k phy.h, ar9002_phy.c.
// This does NOT program the synthesizer, select a regulatory domain, or
// authorize RF output. A snapshot is a diagnostic, not a channel change.
namespace Ath9k { namespace AR9287ChannelPlan {

constexpr uint32_t kSynthControl = 0x9874U;
constexpr uint32_t kRXChainmask = 0x99a4U;
constexpr uint32_t kPHYActive = 0x981cU;
constexpr uint32_t kSynth2GFlags = 0x30000000U; // bMode=1, fracMode=1
constexpr uint32_t kSynthDivisor = 15U;
constexpr uint8_t kHT20WidthMHz = 20;

enum class Result : uint8_t {
    PreparedReadOnly, UnsupportedSilicon, InvalidChains, UnsupportedChannel,
    InvalidBAR, PrerequisitesMissing, Unreadable,
};

struct Report {
    Result result = Result::PrerequisitesMissing;
    uint8_t channel = 0;
    uint8_t widthMHz = 0;
    uint16_t frequencyMHz = 0;
    uint32_t synthSelection = 0;
    uint32_t synthProposedLow30 = 0;
    uint32_t synthInitial = 0;
    uint32_t synthPreservingUpperBits = 0;
    uint32_t rxChainmaskInitial = 0;
    uint32_t phyActiveInitial = 0;
    uint8_t readCount = 0;
    bool japanCCK = false;
    bool writesAllowed = false;
    bool transmitAllowed = false;
};

constexpr uint16_t frequencyMHz(uint8_t channel)
{
    return channel >= 1 && channel <= 13
        ? static_cast<uint16_t>(2412U + (channel - 1U) * 5U)
        : (channel == 14 ? 2484U : 0U);
}

constexpr uint32_t selection(uint16_t frequency)
{
    return (static_cast<uint32_t>(frequency) * 0x10000U) / kSynthDivisor;
}

constexpr uint32_t synthLow30(uint16_t frequency)
{
    return kSynth2GFlags | selection(frequency);
}

static_assert(frequencyMHz(1) == 2412 && frequencyMHz(13) == 2472 &&
              frequencyMHz(14) == 2484 && frequencyMHz(0) == 0,
              "AR9287 2G channels");
static_assert((synthLow30(2412) & 0xC0000000U) == 0,
              "AR9002 synthesizer upper bits must be preserved");

inline Result prepare(const SiliconRevision &silicon, uint8_t txMask,
                      uint8_t rxMask, uint8_t channel, uint64_t barLength,
                      bool prerequisites, Report &out)
{
    out = {};
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return out.result = Result::UnsupportedSilicon;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return out.result = Result::InvalidChains;
    // HT20 is not a valid mode on the Japan-only 2484 MHz channel 14.
    // That channel needs a separate 11b-only path and CCK FIR profile.
    if (!frequencyMHz(channel) || channel == 14)
        return out.result = Result::UnsupportedChannel;
    if (!ReadOnlyMMIO::valid32(barLength, kSynthControl) ||
        !ReadOnlyMMIO::valid32(barLength, kRXChainmask) ||
        !ReadOnlyMMIO::valid32(barLength, kPHYActive))
        return out.result = Result::InvalidBAR;
    if (!prerequisites)
        return out.result = Result::PrerequisitesMissing;

    out.channel = channel;
    out.widthMHz = kHT20WidthMHz;
    out.frequencyMHz = frequencyMHz(channel);
    out.synthSelection = selection(out.frequencyMHz);
    out.synthProposedLow30 = synthLow30(out.frequencyMHz);
    out.japanCCK = (channel == 14);
    return out.result = Result::PreparedReadOnly;
}

inline Result inspect(const ReadOnlyMMIO &mmio, Report &out)
{
    if (out.result != Result::PreparedReadOnly)
        return out.result;
    uint32_t value = 0;
    if (!mmio.read32(kSynthControl, value) || value == 0xffffffffU)
        return out.result = Result::Unreadable;
    out.synthInitial = value;
    out.synthPreservingUpperBits = (value & 0xC0000000U) |
                                    out.synthProposedLow30;
    ++out.readCount;
    if (!mmio.read32(kRXChainmask, value) || value == 0xffffffffU)
        return out.result = Result::Unreadable;
    out.rxChainmaskInitial = value;
    ++out.readCount;
    if (!mmio.read32(kPHYActive, value) || value == 0xffffffffU)
        return out.result = Result::Unreadable;
    out.phyActiveInitial = value;
    ++out.readCount;
    return out.result;
}

inline const char *resultName(Result status)
{
    switch (status) {
    case Result::PreparedReadOnly: return "channel-2g-ht20-planned-read-only";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::InvalidChains: return "invalid-eeprom-chain-masks";
    case Result::UnsupportedChannel: return "unsupported-2g-channel";
    case Result::InvalidBAR: return "invalid-bar0";
    case Result::PrerequisitesMissing: return "ini-preflight-incomplete";
    case Result::Unreadable: return "channel-snapshot-unreadable";
    }
    return "unknown-channel-status";
}

} } // namespace Ath9k::AR9287ChannelPlan
