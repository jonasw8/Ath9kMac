#include "ChipCatalog.hpp"

namespace Ath9k {

namespace {

// PCI identities and silicon versions follow ath9k/pci.c and reg.h.
constexpr ChipProfile kChips[] = {
    // Three RF chains on AR5008 can carry at most two spatial streams.
    { kAtherosVendorID, 0x0023, "AR5416", Family::AR5008,
      EepromLayout::Default, { 2, true, true, true }, 0x0d, false },
    { kAtherosVendorID, 0x0024, "AR5418", Family::AR5008,
      EepromLayout::Default, { 2, true, true, true }, 0x0c },
    { kAtherosVendorID, 0x0027, "AR9160", Family::AR5008,
      EepromLayout::Default, { 2, true, true, true }, 0x40, false },
    { kAtherosVendorID, 0x0029, "AR9280 PCI", Family::AR9002,
      EepromLayout::Default, { 2, true, true, true }, 0x80, false },
    { kAtherosVendorID, 0x002a, "AR9280", Family::AR9002,
      EepromLayout::Default, { 2, true, true, true }, 0x80 },
    { kAtherosVendorID, 0x002b, "AR9285", Family::AR9002,
      EepromLayout::FourK, { 1, true, false, true }, 0xc0 },
    { kAtherosVendorID, 0x002c, "AR2427", Family::AR9002,
      EepromLayout::FourK, { 1, true, false, false }, 0xc0 },
    { kAtherosVendorID, 0x002d, "AR9287 PCI", Family::AR9002,
      EepromLayout::AR9287, { 2, true, false, true }, 0x180, false },
    { kAtherosVendorID, 0x002e, "AR9287", Family::AR9002,
      EepromLayout::AR9287, { 2, true, false, true }, 0x180 },
    { kAtherosVendorID, 0x0030, "AR9300", Family::AR9003,
      EepromLayout::AR9300, { 3, true, true, true }, 0x1c0 },
    { kAtherosVendorID, 0x0032, "AR9485", Family::AR9004,
      EepromLayout::AR9300, { 1, true, false, true }, 0x240 },
    { kAtherosVendorID, 0x0033, "AR9580", Family::AR9004,
      EepromLayout::AR9300, { 3, true, true, true }, 0x1c0 },
    { kAtherosVendorID, 0x0034, "AR9462", Family::AR9004,
      EepromLayout::AR9300, { 2, true, true, true }, 0x280 },
    { kAtherosVendorID, 0x0036, "AR9565 / QCA9565", Family::AR9004,
      EepromLayout::AR9300, { 1, true, false, true }, 0x2c0 },
    { kAtherosVendorID, 0x0037, "AR1111", Family::AR9004,
      EepromLayout::AR9300, { 1, true, false, true }, 0x240 },
};

} // namespace

const ChipProfile *findChip(uint16_t vendorID, uint16_t deviceID)
{
    for (const auto &chip : kChips) {
        if (chip.vendorID == vendorID && chip.deviceID == deviceID)
            return &chip;
    }
    return nullptr;
}

RevisionRange stationRevisionRange(const ChipProfile &chip)
{
    // Each range has a matching table in ar9002_hw.c / ar9003_hw.c.
    switch(chip.deviceID){
    case 0x0023: case 0x0024: return {0,2};
    case 0x0027: return {0,1};
    case 0x0029: case 0x002a: return {1,2};
    case 0x002b: case 0x002c: return {2,2};
    case 0x002d: case 0x002e: return {1,3};
    case 0x0030: return {2,3};
    case 0x0032: case 0x0037: return {1,1};
    case 0x0033: return {4,4};
    case 0x0034: return {2,3};
    case 0x0036: return {0,2};
    default:return {255,0};
    }
}

const char *familyName(Family family)
{
    switch (family) {
    case Family::AR5008: return "AR5008/AR9001";
    case Family::AR9002: return "AR9002";
    case Family::AR9003: return "AR9003";
    case Family::AR9004: return "AR9004";
    }
    return "Unknown";
}

const char *eepromLayoutName(EepromLayout layout)
{
    switch (layout) {
    case EepromLayout::Default: return "Default";
    case EepromLayout::FourK: return "4K";
    case EepromLayout::AR9287: return "AR9287";
    case EepromLayout::AR9300: return "AR9300";
    }
    return "Unknown";
}

} // namespace Ath9k
