#pragma once

#include <stdint.h>

namespace Ath9k {

// ath9k AR_SREV register for PCI/PCIe AR9287 (not the SoC variants).
constexpr uint32_t kAR9287SREVOffset = 0x4020;
constexpr uint16_t kAR9287MACVersion = 0x0180;

struct SiliconRevision {
    uint32_t raw;
    uint16_t macVersion;
    uint8_t macRevision;
    bool extended;
    bool valid;
};

// Mirrors the legacy/extended AR_SREV bit layout in Linux ath9k/hw.c.
constexpr SiliconRevision decodeSREV(uint32_t raw)
{
    if (raw == 0 || raw == 0xffffffffU || raw == 0xdeadbeefU ||
        raw == 0xbaadf00dU || raw == 0xfeeefeeeU)
        return {raw, 0, 0, false, false};

    const uint8_t id = static_cast<uint8_t>(raw & 0xffU);
    if (id == 0xffU) {
        return {raw,
                static_cast<uint16_t>((raw & 0xfffc0000U) >> 12),
                static_cast<uint8_t>((raw & 0x00000f00U) >> 8),
                true,
                true};
    }

    return {raw,
            static_cast<uint16_t>((id & 0xf0U) >> 4),
            static_cast<uint8_t>(id & 0x07U),
            false,
            true};
}

constexpr bool isAR9287(const SiliconRevision &rev)
{
    return rev.valid && rev.extended && rev.macVersion == kAR9287MACVersion;
}

} // namespace Ath9k
