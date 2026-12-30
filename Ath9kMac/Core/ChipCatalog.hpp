#pragma once

#include <stdint.h>

namespace Ath9k {

constexpr uint16_t kAtherosVendorID = 0x168c;

enum class Family : uint8_t {
    AR5008,
    AR9002,
    AR9003,
    AR9004,
};

enum class EepromLayout : uint8_t {
    Default,
    FourK,
    AR9287,
    AR9300,
};

struct RadioLimits {
    uint8_t maxSpatialStreams;
    bool band2GHz;
    bool band5GHz;
    bool ht40;
};

// These are silicon limits, not the capabilities of an individual board.
// Actual TX/RX chains, allowed channels and power limits come from EEPROM.
struct ChipProfile {
    uint16_t vendorID;
    uint16_t deviceID;
    const char *name;
    Family family;
    EepromLayout eepromLayout;
    RadioLimits limits;
    uint16_t macVersion=0;
    bool pcie=true;
};

const ChipProfile *findChip(uint16_t vendorID, uint16_t deviceID);
inline bool ar9287Station(const ChipProfile *chip){
    return chip&&chip->family==Family::AR9002&&chip->eepromLayout==EepromLayout::AR9287;
}
struct RevisionRange { uint8_t minimum,maximum; };
RevisionRange stationRevisionRange(const ChipProfile &);
const char *familyName(Family family);
const char *eepromLayoutName(EepromLayout layout);

} // namespace Ath9k
