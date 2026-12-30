#pragma once

#include <stddef.h>
#include <stdint.h>

// Portable parser for a future RX-only beacon diagnostic. Frame bytes must
// already have passed descriptor ownership, DMA length and FCS validation.
// This parser never transmits, installs keys or touches MMIO.
namespace Ath9k { namespace BeaconParser {

constexpr size_t kFixedBeaconLength = 36; // 24-byte MAC + 12-byte body
constexpr size_t kMaximumFrameLength = 4096;
constexpr size_t kMaximumSSIDLength = 32;

enum class Result : uint8_t {
    Complete, InvalidInput, InvalidLength, NotBeacon, MalformedIE,
    MissingSSID, OversizedSSID
};

struct Beacon {
    uint8_t bssid[6] = {};
    char printableSSID[kMaximumSSIDLength + 1] = {};
    uint8_t ssidLength = 0;
    bool hiddenSSID = false;
    bool channelPresent = false;
    uint8_t channel = 0;
};

inline Result parse(const uint8_t *frame, size_t length, Beacon &out,bool probeResponse=false)
{
    out = {};
    if (!frame) return Result::InvalidInput;
    if (length < kFixedBeaconLength || length > kMaximumFrameLength)
        return Result::InvalidLength;

    // MAC header frame-control: management type=0, beacon subtype=8;
    // do not accept encrypted or to/from-DS variants as ordinary beacons.
    const uint16_t control = static_cast<uint16_t>(frame[0]) |
        (static_cast<uint16_t>(frame[1]) << 8);
    if ((control & 0x43ffU) != 0x0080U &&
        (!probeResponse || (control & 0x43ffU) != 0x0050U))
        return Result::NotBeacon;

    for (size_t i = 0; i < 6; ++i)
        out.bssid[i] = frame[16 + i];

    bool seenSSID = false;
    for (size_t position = kFixedBeaconLength; position < length;) {
        if (length - position < 2) return Result::MalformedIE;
        const uint8_t id = frame[position++];
        const uint8_t size = frame[position++];
        if (size > length - position) return Result::MalformedIE;
        if (id == 0 && !seenSSID) {
            if (size > kMaximumSSIDLength) return Result::OversizedSSID;
            seenSSID = true;
            out.ssidLength = size;
            out.hiddenSSID = size == 0;
            for (size_t i = 0; i < size; ++i) {
                const uint8_t ch = frame[position + i];
                out.printableSSID[i] = ch >= 32 && ch <= 126
                    ? static_cast<char>(ch) : '?';
            }
            out.printableSSID[size] = '\0';
        } else if (id == 3 && size == 1 && !out.channelPresent) {
            // Channel IE is optional; never assume it overrides tuned RF.
            out.channelPresent = true;
            out.channel = frame[position];
        }
        position += size;
    }
    return seenSSID ? Result::Complete : Result::MissingSSID;
}

} } // namespace Ath9k::BeaconParser
