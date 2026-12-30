#include "Ath9kPCIDevice.hpp"
#include "../Core/Version.hpp"
#include "Ath9kKernelMMIO.hpp"
#include "../Hardware/FamilyOps.hpp"
#include "../Hardware/Families/AR9002/AR9287LinuxParity.hpp"
#include "../Hardware/Families/AR9002/AR9287LinuxRegisters.hpp"
#include "../Hardware/RX/AR9002LegacyRX.hpp"
#include "../Hardware/RX/AR9002RXStatus.hpp"
#include "../Hardware/RX/AR9002RXPreflight.hpp"
#include "../Hardware/RX/AR9002PassiveRXGate.hpp"
#include "../Hardware/Families/AR9002/AR9002CalibrationPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287OperationalStages.hpp"
#include "../Hardware/Families/AR9002/AR9002AGCExecutor.hpp"
#include "../Hardware/Families/AR9002/AR9287BoardExecutor.hpp"
#include "../Hardware/Common/SiliconRevision.hpp"
#include "../Hardware/Families/AR9002/AR9002Reset.hpp"
#include "../Hardware/Families/AR9002/AR9002PowerOn.hpp"
#include "../Hardware/Families/AR9002/AR9002WarmReset.hpp"
#include "../Hardware/Families/AR9002/AR9002PLL.hpp"
#include "../Hardware/Families/AR9002/AR9287PHYPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287INIPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287INIBulkPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287PHYWrite.hpp"
#include "../Hardware/Families/AR9002/AR9287ADDAC.hpp"
#include "../Hardware/Families/AR9002/AR9287INIModeWrite.hpp"
#include "../Hardware/Families/AR9002/AR9287ChainmaskTest.hpp"
#include "../Hardware/Families/AR9002/AR9287ChannelPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287RFPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287BringupPlan.hpp"
#include "../Hardware/EEPROM/AR9287EEPROM.hpp"
#include "../Hardware/EEPROM/AR9287Calibration.hpp"
#include "../Hardware/EEPROM/AR9287NVRAM.hpp"
#include <IOKit/IOLib.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/libkern.h>
#include <libkern/OSAtomic.h>

// Explicit legacy register experiments; disabled by the runtime profile.
bool Ath9kPCIDevice::phyRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !Ath9k::AR9287PHYWrite::allowedRead(offset))
        return false;
    if (offset != Ath9k::AR9287PHYWrite::kPHYBase)
        return powerRead32(owner, offset, value);
    if (!device->_powerMap || !value)
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *value = *reinterpret_cast<const volatile uint32_t *>(address + offset);
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::phyWrite32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_phyRestoreArmed || !device->_powerMap ||
        !Ath9k::AR9287PHYWrite::allowedWrite(offset, value))
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::phyArmRestore(void *owner, uint32_t original)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || device->_phyRestoreArmed ||
        original == 0xffffffffU)
        return false;
    uint32_t value = 0;
    if (!phyRead32(owner, Ath9k::AR9287PHYWrite::kPHYBase, &value) ||
        value != original)
        return false;
    device->_phyPreviousValue = original;
    device->_phyRestoreArmed = true;
    return true;
}

bool Ath9kPCIDevice::phyRestore32(void *owner, uint32_t offset, uint32_t original)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_phyRestoreArmed || !device->_powerMap ||
        offset != Ath9k::AR9287PHYWrite::kPHYBase ||
        original != device->_phyPreviousValue)
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = original;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::addacRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !value ||
        !Ath9k::AR9287ADDAC::allowedRead(offset))
        return false;
    if (Ath9k::AR9002PLL::allowedRead(offset))
        return powerRead32(owner, offset, value);
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *value = *reinterpret_cast<const volatile uint32_t *>(address + offset);
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::addacWrite32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !device->_addacRestoreArmed ||
        !Ath9k::AR9287ADDAC::allowedWrite(offset, value))
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::addacArmRestore(void *owner, uint32_t phy, uint32_t selector)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || device->_addacRestoreArmed ||
        device->_phyRestoreArmed || phy == 0xffffffffU || selector == 0xffffffffU)
        return false;
    uint32_t actualPHY = 0, actualSelector = 0;
    if (!addacRead32(owner, Ath9k::AR9287ADDAC::kPHYBase, &actualPHY) ||
        !addacRead32(owner, Ath9k::AR9287ADDAC::kADCSerialControl, &actualSelector) ||
        actualPHY != phy || actualSelector != selector)
        return false;
    device->_addacPreviousPHY = phy;
    device->_addacPreviousSelector = selector;
    device->_addacRestoreArmed = true;
    return true;
}

bool Ath9kPCIDevice::addacRestore32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !device->_addacRestoreArmed ||
        !((offset == Ath9k::AR9287ADDAC::kPHYBase &&
           value == device->_addacPreviousPHY) ||
          (offset == Ath9k::AR9287ADDAC::kADCSerialControl &&
           value == device->_addacPreviousSelector)))
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::iniModeRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !value ||
        !Ath9k::AR9287INIModeWrite::allowedRead(offset))
        return false;
    if (Ath9k::AR9002PLL::allowedRead(offset))
        return powerRead32(owner, offset, value);
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *value = *reinterpret_cast<const volatile uint32_t *>(address + offset);
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::iniModeWrite32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !device->_iniModeRestoreArmed ||
        !Ath9k::AR9287INIModeWrite::allowedWrite(offset, value))
        return false;
    bool inArmedSnapshot = false;
    for (size_t i = 0; i < device->_iniModeRestoreCount; ++i) {
        if (offset == Ath9k::AR9287INIModeWrite::kSamples[i].registerOffset &&
            value == Ath9k::AR9287INIModeWrite::kSamples[i].ht20Value) {
            inArmedSnapshot = true;
            break;
        }
    }
    if (!inArmedSnapshot)
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::iniModeArmRestore(void *owner, const uint32_t *values, size_t count)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !values ||
        (count != Ath9k::AR9287INIModeWrite::kBasicSampleCount &&
         count != Ath9k::AR9287INIModeWrite::kExtendedSampleCount &&
         count != Ath9k::AR9287INIModeWrite::kIncrementalSampleCount) ||
        (count == Ath9k::AR9287INIModeWrite::kExtendedSampleCount &&
         device->getProperty("Ath9kExperimentalINIExtended") != kOSBooleanTrue) ||
        (count == Ath9k::AR9287INIModeWrite::kIncrementalSampleCount &&
         device->getProperty("Ath9kExperimentalINIDigital") != kOSBooleanTrue) ||
        device->_iniModeRestoreArmed || device->_chainRestoreArmed ||
        device->_phyRestoreArmed ||
        device->_addacRestoreArmed)
        return false;
    for (size_t i = 0; i < count; ++i) {
        uint32_t actual = 0;
        if (values[i] == 0xffffffffU ||
            !iniModeRead32(owner,
                Ath9k::AR9287INIModeWrite::kSamples[i].registerOffset, &actual) ||
            actual != values[i])
            return false;
    }
    for (size_t i = 0; i < count; ++i)
        device->_iniModePrevious[i] = values[i];
    device->_iniModeRestoreCount = count;
    device->_iniModeRestoreArmed = true;
    return true;
}

bool Ath9kPCIDevice::iniModeRestore32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !device->_iniModeRestoreArmed)
        return false;
    bool exactSnapshot = false;
    for (size_t i = 0; i < device->_iniModeRestoreCount; ++i) {
        if (offset == Ath9k::AR9287INIModeWrite::kSamples[i].registerOffset &&
            value == device->_iniModePrevious[i]) {
            exactSnapshot = true;
            break;
        }
    }
    if (!exactSnapshot)
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::chainRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !value ||
        !Ath9k::AR9287ChainmaskTest::allowedRead(offset))
        return false;
    if (Ath9k::AR9002PLL::allowedRead(offset))
        return powerRead32(owner, offset, value);
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *value = *reinterpret_cast<const volatile uint32_t *>(address + offset);
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::chainArmRestore(void *owner, const uint32_t *values,
                                     size_t count)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !device->_pci || !values ||
        count != Ath9k::AR9287ChainmaskTest::kRegisterCount ||
        device->getProperty("Ath9kExperimentalChainmask") != kOSBooleanTrue ||
        device->_chainRestoreArmed || device->_iniModeRestoreArmed ||
        device->_phyRestoreArmed || device->_addacRestoreArmed ||
        (device->_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U)
        return false;
    uint32_t active = 0;
    if (!chainRead32(owner, Ath9k::AR9287ChainmaskTest::kPHYActive, &active) ||
        active != 0)
        return false;
    for (size_t i = 0; i < count; ++i) {
        uint32_t actual = 0;
        if (values[i] == 0xffffffffU ||
            !chainRead32(owner, Ath9k::AR9287ChainmaskTest::kOffsets[i], &actual) ||
            actual != values[i])
            return false;
    }
    for (size_t i = 0; i < count; ++i)
        device->_chainPrevious[i] = values[i];
    device->_chainRestoreArmed = true;
    return true;
}

bool Ath9kPCIDevice::chainWrite32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_pci || !device->_powerMap ||
        !device->_chainRestoreArmed ||
        (device->_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U ||
        !Ath9k::AR9287ChainmaskTest::allowedWrite(offset, value))
        return false;
    uint32_t active = 0;
    if (!chainRead32(owner, Ath9k::AR9287ChainmaskTest::kPHYActive, &active) ||
        active != 0)
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::chainRestore32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !device->_chainRestoreArmed)
        return false;
    bool matchesSnapshot = false;
    for (size_t i = 0; i < Ath9k::AR9287ChainmaskTest::kRegisterCount; ++i) {
        if (offset == Ath9k::AR9287ChainmaskTest::kOffsets[i] &&
            value == device->_chainPrevious[i]) {
            matchesSnapshot = true;
            break;
        }
    }
    if (!matchesSnapshot)
        return false;
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    OSSynchronizeIO();
    *reinterpret_cast<volatile uint32_t *>(address + offset) = value;
    OSSynchronizeIO();
    return true;
}

void Ath9kPCIDevice::maybeTestPHYWrite(const Ath9k::SiliconRevision &silicon,
                                       uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    // The fourth explicit opt-in requires all earlier experiments and their
    // full EEPROM/INI validation, and never enables bus mastering or TX.
    if (getProperty("Ath9kExperimentalPHY") != kOSBooleanTrue)
        return;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *phy = OSDynamicCast(OSString, getProperty("Ath9kPHYStatus"));
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const bool prerequisites = _powerOnTouched && _pllRestoreArmed &&
        eeprom && eeprom->isEqualTo("validated") &&
        calibration && calibration->isEqualTo("decoded-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        phy && phy->isEqualTo("phy-ini-preflight-read-only") &&
        ini && ini->isEqualTo("ini-tables-validated-read-only");
    if (!_pci || !Ath9k::ar9287Station(_chip) ||
        !_powerMap || !_bar0Map || _phyRestoreArmed || !prerequisites) {
        setProperty("Ath9kPHYWriteStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kPHYWriteStatus", "pci-state-ineligible");
        return;
    }

    const AR9287PHYWrite::Bus bus = {
        this, phyRead32, phyWrite32, phyArmRestore, phyRestore32
    };
    AR9287PHYWrite::Report report;
    const auto result = AR9287PHYWrite::run(
        bus, silicon, txMask, rxMask,
        static_cast<uint64_t>(_powerMap->getLength()), prerequisites, report);
    setProperty("Ath9kPHYWriteStatus", AR9287PHYWrite::resultName(result));
    setProperty("Ath9kPHYWriteStage", AR9287PHYWrite::stageName(report.stage));
    setProperty("Ath9kPHYWriteTouched", report.touched);
    setProperty("Ath9kPHYWriteAccepted", report.writeAccepted);
    setProperty("Ath9kPHYWriteRestored", report.restored);
    setProperty("Ath9kPHYWriteRestoreAttempted", report.restoreAttempted);
    setProperty("Ath9kPHYRegistersWritten", report.writeAccepted);
    if (report.snapshotValid)
        setProperty("Ath9kPHYWriteInitialValue", static_cast<UInt64>(report.initialValue), 32);
    if (report.writeAccepted)
        setProperty("Ath9kPHYWriteReadback", static_cast<UInt64>(report.writtenReadback), 32);
    if (report.restoreAttempted)
        setProperty("Ath9kPHYWriteRestoreReadback", static_cast<UInt64>(report.restoredReadback), 32);
    // If a write failed after reaching MMIO or readback is uncertain, retain
    // the restore token and retry before PLL/RTC shutdown in stop().
    if (report.restored)
        _phyRestoreArmed = false;
    IOLog("Ath9kMac: AR9287 PHY select one-register test %s (stage=%s, touched=%s, restored=%s); full PHY remains uninitialized\n",
          AR9287PHYWrite::resultName(result),
          AR9287PHYWrite::stageName(report.stage),
          report.touched ? "yes" : "no", report.restored ? "yes" : "no");
    if (getProperty("Ath9kExperimentalADDAC") == kOSBooleanTrue) {
        if (result == AR9287PHYWrite::Result::CompleteRestored)
            maybeTestADDAC(silicon, txMask, rxMask);
        else
            setProperty("Ath9kADDACStatus", "phy-write-not-restored");
    }
}

void Ath9kPCIDevice::maybeTestADDAC(const Ath9k::SiliconRevision &silicon,
                                    uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    if (getProperty("Ath9kExperimentalADDAC") != kOSBooleanTrue)
        return;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *phy = OSDynamicCast(OSString, getProperty("Ath9kPHYStatus"));
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const OSString *phyWrite = OSDynamicCast(OSString, getProperty("Ath9kPHYWriteStatus"));
    const bool prerequisites = _powerOnTouched && _pllRestoreArmed &&
        eeprom && eeprom->isEqualTo("validated") &&
        calibration && calibration->isEqualTo("decoded-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        phy && phy->isEqualTo("phy-ini-preflight-read-only") &&
        ini && ini->isEqualTo("ini-tables-validated-read-only") &&
        phyWrite && phyWrite->isEqualTo("phy-select-write-restored");
    if (!_pci || !Ath9k::ar9287Station(_chip) ||
        !_powerMap || !_bar0Map || _phyRestoreArmed ||
        _addacRestoreArmed || !prerequisites) {
        setProperty("Ath9kADDACStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kADDACStatus", "pci-state-ineligible");
        return;
    }

    const AR9287ADDAC::Bus bus = {
        this, addacRead32, addacWrite32, addacArmRestore, addacRestore32
    };
    AR9287ADDAC::Report report;
    const auto result = AR9287ADDAC::run(
        bus, silicon, txMask, rxMask,
        static_cast<uint64_t>(_powerMap->getLength()), prerequisites, report);
    setProperty("Ath9kADDACStatus", AR9287ADDAC::resultName(result));
    setProperty("Ath9kADDACStage", AR9287ADDAC::stageName(report.stage));
    setProperty("Ath9kADDACTouched", report.touched);
    setProperty("Ath9kADDACWriteAccepted", report.writeAccepted);
    setProperty("Ath9kADDACRestored", report.restored);
    setProperty("Ath9kADDACRestoreAttempted", report.restoreAttempted);
    if (report.snapshotValid) {
        setProperty("Ath9kADDACInitialPHY", static_cast<UInt64>(report.initialPHY), 32);
        setProperty("Ath9kADDACInitialSelector", static_cast<UInt64>(report.initialSelector), 32);
    }
    if (report.writeAccepted) {
        setProperty("Ath9kADDACPHYReadback", static_cast<UInt64>(report.phyReadback), 32);
        setProperty("Ath9kADDACExternalReadback", static_cast<UInt64>(report.externalReadback), 32);
        setProperty("Ath9kADDACInternalReadback", static_cast<UInt64>(report.internalReadback), 32);
    }
    if (report.restoreAttempted) {
        setProperty("Ath9kADDACRestorePHYReadback", static_cast<UInt64>(report.restoredPHY), 32);
        setProperty("Ath9kADDACRestoreSelectorReadback", static_cast<UInt64>(report.restoredSelector), 32);
    }
    if (report.restored)
        _addacRestoreArmed = false;
    IOLog("Ath9kMac: AR9287 ADDAC selectors %s (stage=%s, touched=%s, restored=%s); no analog table or RF writes\n",
          AR9287ADDAC::resultName(result), AR9287ADDAC::stageName(report.stage),
          report.touched ? "yes" : "no", report.restored ? "yes" : "no");
    if (getProperty("Ath9kExperimentalINIMode") == kOSBooleanTrue) {
        if (result == AR9287ADDAC::Result::CompleteRestored)
            maybeTestINIMode(silicon, txMask, rxMask);
        else
            setProperty("Ath9kINIModeStatus", "addac-not-restored");
    }
}

void Ath9kPCIDevice::maybeTestINIMode(const Ath9k::SiliconRevision &silicon,
                                       uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    if (getProperty("Ath9kExperimentalINIMode") != kOSBooleanTrue)
        return;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *phy = OSDynamicCast(OSString, getProperty("Ath9kPHYStatus"));
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const OSString *phyWrite = OSDynamicCast(OSString, getProperty("Ath9kPHYWriteStatus"));
    const OSString *addac = OSDynamicCast(OSString, getProperty("Ath9kADDACStatus"));
    const bool prerequisites = _powerOnTouched && _pllRestoreArmed &&
        eeprom && eeprom->isEqualTo("validated") &&
        calibration && calibration->isEqualTo("decoded-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        phy && phy->isEqualTo("phy-ini-preflight-read-only") &&
        ini && ini->isEqualTo("ini-tables-validated-read-only") &&
        phyWrite && phyWrite->isEqualTo("phy-select-write-restored") &&
        addac && addac->isEqualTo("addac-selector-transition-restored");
    if (!_pci || !Ath9k::ar9287Station(_chip) ||
        !_powerMap || !_bar0Map || _phyRestoreArmed ||
        _addacRestoreArmed || _iniModeRestoreArmed || !prerequisites) {
        setProperty("Ath9kINIModeStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kINIModeStatus", "pci-state-ineligible");
        return;
    }

    const AR9287INIModeWrite::Bus bus = {
        this, iniModeRead32, iniModeWrite32,
        iniModeArmRestore, iniModeRestore32
    };
    AR9287INIModeWrite::Report report;
    const auto result = AR9287INIModeWrite::run(
        bus, silicon, txMask, rxMask,
        static_cast<uint64_t>(_powerMap->getLength()), prerequisites, report);
    setProperty("Ath9kINIModeStatus", AR9287INIModeWrite::resultName(result));
    setProperty("Ath9kINIModeStage", AR9287INIModeWrite::stageName(report.stage));
    setProperty("Ath9kINIModeTouched", report.touched);
    setProperty("Ath9kINIModeRestored", report.restored);
    setProperty("Ath9kINIModeRestoreAttempted", report.restoreAttempted);
    setProperty("Ath9kINIModeSnapshotCount", static_cast<UInt64>(report.snapshotCount), 8);
    setProperty("Ath9kINIModeWrittenCount", static_cast<UInt64>(report.writtenCount), 8);
    setProperty("Ath9kINIModeVerifiedCount", static_cast<UInt64>(report.verifiedCount), 8);
    for (size_t i = 0; i < AR9287INIModeWrite::kBasicSampleCount; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "Ath9kINIModeRow%uOffset", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287INIModeWrite::kSamples[i].registerOffset), 32);
        snprintf(key, sizeof(key), "Ath9kINIModeRow%uExpected", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287INIModeWrite::kSamples[i].ht20Value), 32);
        if (i < report.snapshotCount) {
            snprintf(key, sizeof(key), "Ath9kINIModeRow%uInitial", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.initial[i]), 32);
        }
        if (i < report.writtenCount) {
            snprintf(key, sizeof(key), "Ath9kINIModeRow%uReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.programmed[i]), 32);
        }
        if (report.restoreAttempted) {
            snprintf(key, sizeof(key), "Ath9kINIModeRow%uRestoreReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.restoredReadback[i]), 32);
        }
    }
    if (report.restored) {
        _iniModeRestoreArmed = false;
        _iniModeRestoreCount = 0;
    }
    IOLog("Ath9kMac: AR9287 2G/HT20 three-register mode INI sample %s (writes=%u, restored=%s); no full INI/RF activation\n",
          AR9287INIModeWrite::resultName(result),
          static_cast<unsigned>(report.writtenCount), report.restored ? "yes" : "no");
    if (getProperty("Ath9kExperimentalINIExtended") == kOSBooleanTrue) {
        if (result == AR9287INIModeWrite::Result::CompleteRestored)
            maybeTestINIExtended(silicon, txMask, rxMask);
        else
            setProperty("Ath9kINIExtendedStatus", "basic-ini-not-restored");
    }
}

void Ath9kPCIDevice::maybeTestINIExtended(const Ath9k::SiliconRevision &silicon,
                                          uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    if (getProperty("Ath9kExperimentalINIExtended") != kOSBooleanTrue)
        return;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *phy = OSDynamicCast(OSString, getProperty("Ath9kPHYStatus"));
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const OSString *phyWrite = OSDynamicCast(OSString, getProperty("Ath9kPHYWriteStatus"));
    const OSString *addac = OSDynamicCast(OSString, getProperty("Ath9kADDACStatus"));
    const OSString *basic = OSDynamicCast(OSString, getProperty("Ath9kINIModeStatus"));
    const bool prerequisites = _powerOnTouched && _pllRestoreArmed &&
        getProperty("Ath9kExperimentalINIMode") == kOSBooleanTrue &&
        getProperty("Ath9kINIModeRestored") == kOSBooleanTrue &&
        eeprom && eeprom->isEqualTo("validated") &&
        calibration && calibration->isEqualTo("decoded-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        phy && phy->isEqualTo("phy-ini-preflight-read-only") &&
        ini && ini->isEqualTo("ini-tables-validated-read-only") &&
        phyWrite && phyWrite->isEqualTo("phy-select-write-restored") &&
        addac && addac->isEqualTo("addac-selector-transition-restored") &&
        basic && basic->isEqualTo("ini-ht20-samples-restored");
    if (!_pci || !Ath9k::ar9287Station(_chip) ||
        !_powerMap || !_bar0Map || _phyRestoreArmed || _addacRestoreArmed ||
        _iniModeRestoreArmed || _iniModeRestoreCount != 0 || !prerequisites) {
        setProperty("Ath9kINIExtendedStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kINIExtendedStatus", "pci-state-ineligible");
        return;
    }

    const AR9287INIModeWrite::Bus bus = {
        this, iniModeRead32, iniModeWrite32,
        iniModeArmRestore, iniModeRestore32
    };
    AR9287INIModeWrite::Report report;
    const auto result = AR9287INIModeWrite::run(
        bus, silicon, txMask, rxMask,
        static_cast<uint64_t>(_powerMap->getLength()), prerequisites, report,
        AR9287INIModeWrite::kExtendedSampleCount);
    setProperty("Ath9kINIExtendedStatus", AR9287INIModeWrite::resultName(result));
    setProperty("Ath9kINIExtendedStage", AR9287INIModeWrite::stageName(report.stage));
    setProperty("Ath9kINIExtendedTouched", report.touched);
    setProperty("Ath9kINIExtendedRestored", report.restored);
    setProperty("Ath9kINIExtendedRestoreAttempted", report.restoreAttempted);
    setProperty("Ath9kINIExtendedSnapshotCount", static_cast<UInt64>(report.snapshotCount), 8);
    setProperty("Ath9kINIExtendedWrittenCount", static_cast<UInt64>(report.writtenCount), 8);
    setProperty("Ath9kINIExtendedVerifiedCount", static_cast<UInt64>(report.verifiedCount), 8);
    for (size_t i = 0; i < AR9287INIModeWrite::kExtendedSampleCount; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "Ath9kINIExtendedRow%uOffset", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287INIModeWrite::kSamples[i].registerOffset), 32);
        snprintf(key, sizeof(key), "Ath9kINIExtendedRow%uExpected", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287INIModeWrite::kSamples[i].ht20Value), 32);
        if (i < report.snapshotCount) {
            snprintf(key, sizeof(key), "Ath9kINIExtendedRow%uInitial", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.initial[i]), 32);
        }
        if (i < report.writtenCount) {
            snprintf(key, sizeof(key), "Ath9kINIExtendedRow%uReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.programmed[i]), 32);
        }
        if (report.restoreAttempted) {
            snprintf(key, sizeof(key), "Ath9kINIExtendedRow%uRestoreReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.restoredReadback[i]), 32);
        }
    }
    if (report.restored) {
        _iniModeRestoreArmed = false;
        _iniModeRestoreCount = 0;
    }
    IOLog("Ath9kMac: AR9287 2G/HT20 six-register mode INI sample %s (writes=%u, restored=%s); no full INI/RF activation\n",
          AR9287INIModeWrite::resultName(result),
          static_cast<unsigned>(report.writtenCount), report.restored ? "yes" : "no");
    if (getProperty("Ath9kExperimentalINIDigital") == kOSBooleanTrue) {
        if (result == AR9287INIModeWrite::Result::CompleteRestored)
            maybeTestINIDigital(silicon, txMask, rxMask);
        else
            setProperty("Ath9kINIDigitalStatus", "extended-ini-not-restored");
    }
}

void Ath9kPCIDevice::maybeTestINIDigital(const Ath9k::SiliconRevision &silicon,
                                          uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    if (getProperty("Ath9kExperimentalINIDigital") != kOSBooleanTrue)
        return;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *phy = OSDynamicCast(OSString, getProperty("Ath9kPHYStatus"));
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const OSString *bulk = OSDynamicCast(OSString, getProperty("Ath9kINIBulkPlanStatus"));
    const OSString *phyWrite = OSDynamicCast(OSString, getProperty("Ath9kPHYWriteStatus"));
    const OSString *addac = OSDynamicCast(OSString, getProperty("Ath9kADDACStatus"));
    const OSString *basic = OSDynamicCast(OSString, getProperty("Ath9kINIModeStatus"));
    const OSString *extended = OSDynamicCast(OSString, getProperty("Ath9kINIExtendedStatus"));
    const bool prerequisites = _powerOnTouched && _pllRestoreArmed &&
        getProperty("Ath9kExperimentalINIMode") == kOSBooleanTrue &&
        getProperty("Ath9kExperimentalINIExtended") == kOSBooleanTrue &&
        getProperty("Ath9kINIModeRestored") == kOSBooleanTrue &&
        getProperty("Ath9kINIExtendedRestored") == kOSBooleanTrue &&
        eeprom && eeprom->isEqualTo("validated") &&
        calibration && calibration->isEqualTo("decoded-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        phy && phy->isEqualTo("phy-ini-preflight-read-only") &&
        ini && ini->isEqualTo("ini-tables-validated-read-only") &&
        bulk && bulk->isEqualTo("ini-full-table-plan-validated-no-writes") &&
        phyWrite && phyWrite->isEqualTo("phy-select-write-restored") &&
        addac && addac->isEqualTo("addac-selector-transition-restored") &&
        basic && basic->isEqualTo("ini-ht20-samples-restored") &&
        extended && extended->isEqualTo("ini-ht20-samples-restored") &&
        getProperty("Ath9kINIBulkWritesEnabled") == kOSBooleanFalse &&
        getProperty("Ath9kINIBulkRegistersWritten") == kOSBooleanFalse;
    if (!_pci || !Ath9k::ar9287Station(_chip) ||
        !_powerMap || !_bar0Map || _phyRestoreArmed || _addacRestoreArmed ||
        _iniModeRestoreArmed || _iniModeRestoreCount != 0 || !prerequisites) {
        setProperty("Ath9kINIDigitalStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kINIDigitalStatus", "pci-state-ineligible");
        return;
    }

    // Bounded nine-row test (six previously validated and three new
    // mode-register candidates), never the 714-row bulk plan.
    const AR9287INIModeWrite::Bus bus = {
        this, iniModeRead32, iniModeWrite32,
        iniModeArmRestore, iniModeRestore32
    };
    AR9287INIModeWrite::Report report;
    const auto result = AR9287INIModeWrite::run(
        bus, silicon, txMask, rxMask,
        static_cast<uint64_t>(_powerMap->getLength()), prerequisites, report,
        AR9287INIModeWrite::kIncrementalSampleCount);
    setProperty("Ath9kINIDigitalStatus", AR9287INIModeWrite::resultName(result));
    setProperty("Ath9kINIDigitalStage", AR9287INIModeWrite::stageName(report.stage));
    setProperty("Ath9kINIDigitalTouched", report.touched);
    setProperty("Ath9kINIDigitalRestored", report.restored);
    setProperty("Ath9kINIDigitalRestoreAttempted", report.restoreAttempted);
    setProperty("Ath9kINIDigitalSnapshotCount", static_cast<UInt64>(report.snapshotCount), 8);
    setProperty("Ath9kINIDigitalWrittenCount", static_cast<UInt64>(report.writtenCount), 8);
    setProperty("Ath9kINIDigitalVerifiedCount", static_cast<UInt64>(report.verifiedCount), 8);
    for (size_t i = 0; i < AR9287INIModeWrite::kIncrementalSampleCount; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "Ath9kINIDigitalRow%uOffset", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287INIModeWrite::kSamples[i].registerOffset), 32);
        snprintf(key, sizeof(key), "Ath9kINIDigitalRow%uExpected", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287INIModeWrite::kSamples[i].ht20Value), 32);
        if (i < report.snapshotCount) {
            snprintf(key, sizeof(key), "Ath9kINIDigitalRow%uInitial", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.initial[i]), 32);
        }
        if (i < report.writtenCount) {
            snprintf(key, sizeof(key), "Ath9kINIDigitalRow%uReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.programmed[i]), 32);
        }
        if (report.restoreAttempted) {
            snprintf(key, sizeof(key), "Ath9kINIDigitalRow%uRestoreReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.restoredReadback[i]), 32);
        }
    }
    if (report.restored) {
        _iniModeRestoreArmed = false;
        _iniModeRestoreCount = 0;
    }
    IOLog("Ath9kMac: AR9287 2G/HT20 nine-register incremental PHY sample %s (writes=%u, restored=%s); no bulk/analog/RF activation\n",
          AR9287INIModeWrite::resultName(result),
          static_cast<unsigned>(report.writtenCount), report.restored ? "yes" : "no");
    if (getProperty("Ath9kExperimentalChainmask") == kOSBooleanTrue) {
        if (result == AR9287INIModeWrite::Result::CompleteRestored)
            maybeTestChainmask(silicon, txMask, rxMask);
        else
            setProperty("Ath9kChainmaskStatus", "nine-ini-not-restored");
    }
}

void Ath9kPCIDevice::maybeTestChainmask(const Ath9k::SiliconRevision &silicon,
                                         uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    if (getProperty("Ath9kExperimentalChainmask") != kOSBooleanTrue)
        return;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *bulk = OSDynamicCast(OSString, getProperty("Ath9kINIBulkPlanStatus"));
    const OSString *digital = OSDynamicCast(OSString, getProperty("Ath9kINIDigitalStatus"));
    const bool prerequisites = _powerOnTouched && _pllRestoreArmed &&
        eeprom && eeprom->isEqualTo("validated") &&
        calibration && calibration->isEqualTo("decoded-read-only") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        bulk && bulk->isEqualTo("ini-full-table-plan-validated-no-writes") &&
        digital && digital->isEqualTo("ini-ht20-samples-restored") &&
        getProperty("Ath9kINIDigitalRestored") == kOSBooleanTrue &&
        getProperty("Ath9kINIBulkWritesEnabled") == kOSBooleanFalse &&
        getProperty("Ath9kINIBulkRegistersWritten") == kOSBooleanFalse &&
        getProperty("Ath9kHardwareInitialized") == kOSBooleanFalse;
    if (!_pci || !Ath9k::ar9287Station(_chip) || !_powerMap ||
        !_bar0Map || _chainRestoreArmed || _iniModeRestoreArmed ||
        _phyRestoreArmed || _addacRestoreArmed || !prerequisites) {
        setProperty("Ath9kChainmaskStatus", "preconditions-failed");
        return;
    }
    if ((_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U) {
        setProperty("Ath9kChainmaskStatus", "pci-state-ineligible");
        return;
    }

    const AR9287ChainmaskTest::Bus bus = {
        this, chainRead32, chainWrite32, chainArmRestore, chainRestore32
    };
    AR9287ChainmaskTest::Report report;
    const auto result = AR9287ChainmaskTest::run(
        bus, silicon, txMask, rxMask, static_cast<uint64_t>(_powerMap->getLength()),
        prerequisites, report);
    setProperty("Ath9kChainmaskStatus", AR9287ChainmaskTest::resultName(result));
    setProperty("Ath9kChainmaskStage", AR9287ChainmaskTest::stageName(report.stage));
    setProperty("Ath9kChainmaskTouched", report.touched);
    setProperty("Ath9kChainmaskRestored", report.restored);
    setProperty("Ath9kChainmaskRestoreAttempted", report.restoreAttempted);
    setProperty("Ath9kChainmaskSnapshotCount", static_cast<UInt64>(report.snapshotCount), 8);
    setProperty("Ath9kChainmaskWrittenCount", static_cast<UInt64>(report.writtenCount), 8);
    setProperty("Ath9kChainmaskVerifiedCount", static_cast<UInt64>(report.verifiedCount), 8);
    setProperty("Ath9kChainmaskPHYActiveReadback", static_cast<UInt64>(report.phyActive), 32);
    for (size_t i = 0; i < AR9287ChainmaskTest::kRegisterCount; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "Ath9kChainmaskRegister%uOffset", static_cast<unsigned>(i));
        setProperty(key, static_cast<UInt64>(AR9287ChainmaskTest::kOffsets[i]), 32);
        if (i < report.snapshotCount) {
            snprintf(key, sizeof(key), "Ath9kChainmaskRegister%uInitial", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.initial[i]), 32);
        }
        if (i < report.writtenCount) {
            snprintf(key, sizeof(key), "Ath9kChainmaskRegister%uReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.programmed[i]), 32);
        }
        if (report.restoreAttempted) {
            snprintf(key, sizeof(key), "Ath9kChainmaskRegister%uRestoreReadback", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(report.restoredReadback[i]), 32);
        }
    }
    if (report.restored)
        _chainRestoreArmed = false;
    IOLog("Ath9kMac: AR9287 RX/CAL/TX chainmask snapshot-test %s (writes=%u, restored=%s); PHY/TX remain disabled\n",
          AR9287ChainmaskTest::resultName(result),
          static_cast<unsigned>(report.writtenCount), report.restored ? "yes" : "no");
}

bool Ath9kPCIDevice::fullBringupEnabled()
{
    return getProperty("Ath9kExperimentalFullBringup") == kOSBooleanTrue;
}

bool Ath9kPCIDevice::fullRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    return device && Ath9k::Ath9kKernelMMIO::read32(device->_powerMap,
                                                    offset, value);
}

bool Ath9kPCIDevice::fullArm(void *owner, size_t count)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_fullTransactionRunning || !device->_fullJournal ||
        count != device->_fullJournalCount + 1 ||
        count > Ath9k::AR9287FullBringup::kJournalCapacity)
        return false;
    device->_fullJournalCount = count;
    return true;
}

bool Ath9kPCIDevice::fullWrite32(void *owner, uint32_t offset, uint32_t value)
{
    using namespace Ath9k;
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_fullTransactionRunning ||
        !device->fullBringupEnabled() || !device->_fullJournal ||
        !device->_fullJournalCount || !device->_pci || !device->_powerMap ||
        (device->_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U ||
        !ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    const auto &entry = device->_fullJournal[device->_fullJournalCount - 1];
    if (entry.offset != offset) return false;

    bool allowed = (offset == AR9287FullBringup::kPHYSelect &&
                    value == AR9287FullBringup::kPHYSelectValue) ||
                   (offset == AR9287FullBringup::kADCSerial &&
                    (value == AR9287FullBringup::kADCExternal ||
                     value == AR9287FullBringup::kADCInternal)) ||
                   (AR9287ChainmaskTest::maskOffset(offset) &&
                    value == AR9287ChainmaskTest::kMask2x2) ||
                   (offset == AR9287ChannelPlan::kSynthControl &&
                    value == ((entry.previous & 0xc0000000U) |
                        AR9287ChannelPlan::synthLow30(2412)));
    // PHY_ACTIVE=1 is NEVER an INI row. Authorize only when the
    // calibrated operational state machine explicitly grants it.
    // The legacy pulse experiment remains blocked on real devices.
    allowed = allowed ||
        (offset == AR9287ChannelPlan::kPHYActive && value == 1U &&
         entry.previous == 0U &&
         device->_phyProbeWriteAuthorized &&
         device->getProperty("Ath9kExperimentalINISurvey") == kOSBooleanTrue &&
         device->getProperty("Ath9kExperimentalPHYProbe") == kOSBooleanTrue);
    for (size_t i = 0; !allowed && i < AR9287INIBulkPlan::kTotalCount; ++i) {
        const auto row = AR9287INIBulkPlan::at(i);
        allowed = row.offset == offset && row.value == value &&
                  AR9287FullBringup::allowedTableRow(offset, value);
    }
    if (!allowed || device->_recoveryUncertain) return false;
    return Ath9k::Ath9kKernelMMIO::write32(device->_powerMap,
                                              offset, value);
}

bool Ath9kPCIDevice::fullRestore32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_fullJournal || !device->_powerMap || !device->_pci ||
        (device->_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U ||
        !Ath9k::ReadOnlyMMIO::valid32(device->_powerMap->getLength(), offset))
        return false;
    bool authorizedSnapshot = false;
    for (size_t i = 0; i < device->_fullJournalCount; ++i) {
        const auto &entry = device->_fullJournal[i];
        if (entry.offset != offset) continue;
        // A later opaque write invalidates all earlier snapshots of this
        // address, even if the earlier value looked trustworthy.
        if (!entry.snapshotTrusted || entry.readbackUnverified) return false;
        if (entry.previous == value) authorizedSnapshot = true;
    }
    if (!authorizedSnapshot) return false;
    return Ath9k::Ath9kKernelMMIO::write32(device->_powerMap,
                                              offset, value);
}

void Ath9kPCIDevice::maybeRunFullBringup(const Ath9k::SiliconRevision &silicon,
                                          uint8_t txMask, uint8_t rxMask,
                                          const Ath9k::AR9287INIBulkPlan::Report &bulk)
{
    using namespace Ath9k;
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *cal = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const OSString *channel = OSDynamicCast(OSString, getProperty("Ath9kChannelPlanStatus"));
    const bool prerequisites = _pci && Ath9k::ar9287Station(_chip) &&
        _powerMap && _bar0Map && _powerOnTouched && _pllRestoreArmed &&
        !_recoveryUncertain && _hardwareLifecycle.phase() == Ath9k::HWPhase::PCIReady &&
        _fullJournal == nullptr && !_phyRestoreArmed && !_addacRestoreArmed &&
        !_iniModeRestoreArmed && !_chainRestoreArmed &&
        eeprom && eeprom->isEqualTo("validated") &&
        cal && cal->isEqualTo("decoded-read-only") &&
        ini && ini->isEqualTo("ini-tables-validated-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        channel && channel->isEqualTo("channel-2g-ht20-planned-read-only") &&
        bulk.rowCount == AR9287INIBulkPlan::kTotalCount;
    if (!prerequisites) {
        setProperty("Ath9kFullBringupStatus", _recoveryUncertain ?
            "recovery-uncertain-power-cycle-required" : "preflight-incomplete");
        return;
    }

    _fullJournal = static_cast<AR9287FullBringup::JournalEntry *>(
        IOMalloc(sizeof(AR9287FullBringup::JournalEntry) *
                 AR9287FullBringup::kJournalCapacity));
    if (!_fullJournal) {
        setProperty("Ath9kFullBringupStatus", "journal-allocation-failed");
        return;
    }
    if (!_hardwareLifecycle.beginDiagnostic()) {
        IOFree(_fullJournal, sizeof(AR9287FullBringup::JournalEntry) *
                             AR9287FullBringup::kJournalCapacity);
        _fullJournal = nullptr;
        setProperty("Ath9kFullBringupStatus", "state-transition-denied");
        return;
    }
    setProperty("Ath9kHardwarePhase", Ath9k::phaseName(_hardwareLifecycle.phase()));
    _fullJournalCount = 0;
    const bool surveyEnabled = fullBringupEnabled() &&
        getProperty("Ath9kExperimentalINISurvey") == kOSBooleanTrue;
    // The 0.0.28 diagnostic pulse preceded RF board values/calibration.
    // Do not repeat it in a real kernel until a complete operational
    // sequence has been ported; the portable routine remains host-testable.
    const bool requestedPHYProbe = surveyEnabled &&
        getProperty("Ath9kExperimentalPHYProbe") == kOSBooleanTrue;
    const bool phyProbeEnabled = false;
    setProperty("Ath9kPHYProbeSafetyBlock", requestedPHYProbe ?
        "blocked-until-calibration-and-rf-complete" : "not-requested");
    const AR9287FullBringup::Bus bus = {
        this, fullRead32, fullArm, fullWrite32, fullRestore32, powerDelay
    };
    AR9287FullBringup::Report report;
    const UInt16 command = _pci->configRead16(kIOPCIConfigCommand);
    _fullTransactionRunning = true;
    auto status = Ath9kHAL::surveyAR9287(
        bus, silicon, txMask, rxMask, _powerMap->getLength(),
        (command & 0x0002U) != 0, (command & 0x0004U) != 0,
        _fullJournal, AR9287FullBringup::kJournalCapacity, report,
        surveyEnabled, phyProbeEnabled);
    _fullTransactionRunning = false;
    _fullSurveyEnabled = report.surveyEnabled;
    setProperty("Ath9kFullBringupINIRowsWritten", static_cast<UInt64>(report.iniWritten), 16);
    setProperty("Ath9kFullBringupChainWrites", static_cast<UInt64>(report.chainWritten), 8);
    setProperty("Ath9kFullBringupSynthProgrammed", report.synthesizerWritten);
    setProperty("Ath9kFullBringupStage", AR9287FullBringup::stageName(report.stage));
    setProperty("Ath9kFullBringupJournalCount", static_cast<UInt64>(report.armed), 16);
    setProperty("Ath9kFullBringupReadbackVerified", static_cast<UInt64>(report.verified), 16);
    setProperty("Ath9kFullBringupCCAMaskedReadbackCount", static_cast<UInt64>(report.ccaMaskedReadbacks), 16);
    setProperty("Ath9kFullBringupCCAMinPowerMask", static_cast<UInt64>(AR9287FullBringup::kCCAMinPowerFieldMask), 32);
    setProperty("Ath9kFullBringupC968Policy", surveyEnabled ?
                "record-unverified-continue-always-rollback" : "diagnostic-strict-no-bypass");
    setProperty("Ath9kPHYProbeRequested", report.phyProbeRequested);
    setProperty("Ath9kPHYProbeStarted", report.phyProbeStarted);
    setProperty("Ath9kPHYProbeCompleted", report.phyProbeCompleted);
    setProperty("Ath9kPHYProbeOffWritten", report.phyProbeOffWritten);
    setProperty("Ath9kPHYProbeOffVerified", report.phyProbeOffVerified);
    setProperty("Ath9kPHYProbeDelayValid", report.phyProbeDelayValid);
    setProperty("Ath9kPHYProbeWaitUs", static_cast<UInt64>(report.phyProbeWaitUs), 16);
    if (report.phyProbeDelayValid)
        setProperty("Ath9kPHYProbeRXDelayRaw", static_cast<UInt64>(report.phyProbeRXDelayRaw), 32);
    setProperty("Ath9kPHYProbeActiveValid", report.phyProbeActiveValid);
    if (report.phyProbeActiveValid)
        setProperty("Ath9kPHYProbeActiveReadback", static_cast<UInt64>(report.phyProbeActiveReadback), 32);
    setProperty("Ath9kPHYProbeC968Valid", report.phyProbeC968Valid);
    if (report.phyProbeC968Valid)
        setProperty("Ath9kPHYProbeC968Readback", static_cast<UInt64>(report.phyProbeC968Readback), 32);
    setProperty("Ath9kPHYProbeRXGainValid", report.phyProbeRXGainValid);
    if (report.phyProbeRXGainValid)
        setProperty("Ath9kPHYProbeRXGainReadback", static_cast<UInt64>(report.phyProbeRXGainReadback), 32);
    setProperty("Ath9kPHYProbeModeValid", report.phyProbeModeValid);
    if (report.phyProbeModeValid)
        setProperty("Ath9kPHYProbeModeReadback", static_cast<UInt64>(report.phyProbeModeReadback), 32);
    setProperty("Ath9kPHYProbeStatus", !report.phyProbeRequested ?
                "disabled" : !report.phyProbeStarted ?
                "not-started" : !report.phyProbeCompleted ?
                "started-incomplete-recovery-required" :
                !report.phyProbeOffVerified ?
                "phy-off-unverified-recovery-required" :
                "pulse-complete-phy-off-not-calibrated");
    setProperty("Ath9kFullBringupSurveyEnabled", surveyEnabled);
    setProperty("Ath9kFullBringupSurveyLimit",
                static_cast<UInt64>(AR9287FullBringup::kSurveyMaxMismatches), 8);
    setProperty("Ath9kFullBringupSurveyMismatchCount",
                static_cast<UInt64>(report.surveyMismatchCount), 8);
    setProperty("Ath9kFullBringupSurveyTotalMismatches",
                static_cast<UInt64>(report.surveyTotalMismatches), 16);
    setProperty("Ath9kFullBringupSurveyUnreportedMismatches",
                static_cast<UInt64>(report.surveyTotalMismatches - report.surveyMismatchCount), 16);
    setProperty("Ath9kFullBringupSurveyModeMismatches",
                static_cast<UInt64>(report.surveyModeMismatches), 16);
    setProperty("Ath9kFullBringupSurveyRXGainMismatches",
                static_cast<UInt64>(report.surveyRXGainMismatches), 16);
    setProperty("Ath9kFullBringupSurveyTXGainMismatches",
                static_cast<UInt64>(report.surveyTXGainMismatches), 16);
    setProperty("Ath9kFullBringupSurveyCommonMismatches",
                static_cast<UInt64>(report.surveyCommonMismatches), 16);
    setProperty("Ath9kFullBringupSurveyCCKMismatches",
                static_cast<UInt64>(report.surveyCCKMismatches), 16);
    setProperty("Ath9kPassiveRXStatus", "not-implemented-calibration-irq-dma-required");
    setProperty("Ath9kPassiveRXReady", Ath9kHAL::passiveRXReadiness().ready());
    setProperty("Ath9kFullBringupSurveyLimitReached", report.surveyLimitReached);
    setProperty("Ath9kFullBringupSurveySampleLimitReached",
                report.surveyMismatchCount == AR9287FullBringup::kSurveyMaxMismatches);
    setProperty("Ath9kFullBringupSurveyDeferredReached", report.surveyDeferredReached);
    setProperty("Ath9kFullBringupSurveyDeferredCompared",
                static_cast<UInt64>(report.surveyDeferredCompared), 16);
    setProperty("Ath9kFullBringupSurveyDeferredMismatchCount",
                static_cast<UInt64>(report.surveyDeferredMismatchCount), 16);
    setProperty("Ath9kFullBringupSurveyDeferredReadFailures",
                static_cast<UInt64>(report.surveyDeferredReadFailureCount), 16);
    static const char *const kSurveyNeighborValidKeys[4] = {
        "Ath9kFullBringupSurveyNeighbor9968Valid", "Ath9kFullBringupSurveyNeighborA968Valid",
        "Ath9kFullBringupSurveyNeighborB968Valid", "Ath9kFullBringupSurveyNeighborC968Valid"
    };
    static const char *const kSurveyNeighborReadbackKeys[4] = {
        "Ath9kFullBringupSurveyNeighbor9968", "Ath9kFullBringupSurveyNeighborA968",
        "Ath9kFullBringupSurveyNeighborB968", "Ath9kFullBringupSurveyNeighborC968"
    };
    if (surveyEnabled) {
        for (size_t i = 0; i < 4; ++i) {
            setProperty(kSurveyNeighborValidKeys[i], report.surveyNeighborValid[i]);
            if (report.surveyNeighborValid[i])
                setProperty(kSurveyNeighborReadbackKeys[i],
                            static_cast<UInt64>(report.surveyNeighborReadback[i]), 32);
        }
    }
    if (report.surveyDeferredReached) {
        setProperty("Ath9kFullBringupSurveyDeferredC968Valid", report.surveyDeferredC968Valid);
        if (report.surveyDeferredC968Valid)
            setProperty("Ath9kFullBringupSurveyDeferredC968",
                        static_cast<UInt64>(report.surveyDeferredC968Readback), 32);
        setProperty("Ath9kFullBringupSurveyDeferredPrevModeValid", report.surveyDeferredPreviousModeValid);
        if (report.surveyDeferredPreviousModeValid)
            setProperty("Ath9kFullBringupSurveyDeferredPrevMode",
                        static_cast<UInt64>(report.surveyDeferredPreviousModeReadback), 32);
        setProperty("Ath9kFullBringupSurveyDeferredPHYActiveValid", report.surveyDeferredPHYActiveValid);
        if (report.surveyDeferredPHYActiveValid)
            setProperty("Ath9kFullBringupSurveyDeferredPHYActive",
                        static_cast<UInt64>(report.surveyDeferredPHYActiveReadback), 32);
    }
    static const char *const kSurveyRowKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyRow0", "Ath9kFullBringupSurveyRow1",
        "Ath9kFullBringupSurveyRow2", "Ath9kFullBringupSurveyRow3",
        "Ath9kFullBringupSurveyRow4", "Ath9kFullBringupSurveyRow5",
        "Ath9kFullBringupSurveyRow6", "Ath9kFullBringupSurveyRow7"
    };
    static const char *const kSurveyOffsetKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyOffset0", "Ath9kFullBringupSurveyOffset1",
        "Ath9kFullBringupSurveyOffset2", "Ath9kFullBringupSurveyOffset3",
        "Ath9kFullBringupSurveyOffset4", "Ath9kFullBringupSurveyOffset5",
        "Ath9kFullBringupSurveyOffset6", "Ath9kFullBringupSurveyOffset7"
    };
    static const char *const kSurveyExpectedKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyExpected0", "Ath9kFullBringupSurveyExpected1",
        "Ath9kFullBringupSurveyExpected2", "Ath9kFullBringupSurveyExpected3",
        "Ath9kFullBringupSurveyExpected4", "Ath9kFullBringupSurveyExpected5",
        "Ath9kFullBringupSurveyExpected6", "Ath9kFullBringupSurveyExpected7"
    };
    static const char *const kSurveyObservedKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyObserved0", "Ath9kFullBringupSurveyObserved1",
        "Ath9kFullBringupSurveyObserved2", "Ath9kFullBringupSurveyObserved3",
        "Ath9kFullBringupSurveyObserved4", "Ath9kFullBringupSurveyObserved5",
        "Ath9kFullBringupSurveyObserved6", "Ath9kFullBringupSurveyObserved7"
    };
    static const char *const kSurveyStageKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyStage0", "Ath9kFullBringupSurveyStage1",
        "Ath9kFullBringupSurveyStage2", "Ath9kFullBringupSurveyStage3",
        "Ath9kFullBringupSurveyStage4", "Ath9kFullBringupSurveyStage5",
        "Ath9kFullBringupSurveyStage6", "Ath9kFullBringupSurveyStage7"
    };
    for (size_t i = 0; i < report.surveyMismatchCount; ++i) {
        const auto &m = report.surveyMismatches[i];
        setProperty(kSurveyRowKeys[i], static_cast<UInt64>(m.iniIndex + 1), 16);
        setProperty(kSurveyOffsetKeys[i], static_cast<UInt64>(m.offset), 32);
        setProperty(kSurveyExpectedKeys[i], static_cast<UInt64>(m.expected), 32);
        setProperty(kSurveyObservedKeys[i], static_cast<UInt64>(m.observed), 32);
        setProperty(kSurveyStageKeys[i], AR9287FullBringup::stageName(m.stage));
    }
    static const char *const kDeferredRowKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyDeferredRow0", "Ath9kFullBringupSurveyDeferredRow1",
        "Ath9kFullBringupSurveyDeferredRow2", "Ath9kFullBringupSurveyDeferredRow3",
        "Ath9kFullBringupSurveyDeferredRow4", "Ath9kFullBringupSurveyDeferredRow5",
        "Ath9kFullBringupSurveyDeferredRow6", "Ath9kFullBringupSurveyDeferredRow7"
    };
    static const char *const kDeferredOffsetKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyDeferredOffset0", "Ath9kFullBringupSurveyDeferredOffset1",
        "Ath9kFullBringupSurveyDeferredOffset2", "Ath9kFullBringupSurveyDeferredOffset3",
        "Ath9kFullBringupSurveyDeferredOffset4", "Ath9kFullBringupSurveyDeferredOffset5",
        "Ath9kFullBringupSurveyDeferredOffset6", "Ath9kFullBringupSurveyDeferredOffset7"
    };
    static const char *const kDeferredExpectedKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyDeferredExpected0", "Ath9kFullBringupSurveyDeferredExpected1",
        "Ath9kFullBringupSurveyDeferredExpected2", "Ath9kFullBringupSurveyDeferredExpected3",
        "Ath9kFullBringupSurveyDeferredExpected4", "Ath9kFullBringupSurveyDeferredExpected5",
        "Ath9kFullBringupSurveyDeferredExpected6", "Ath9kFullBringupSurveyDeferredExpected7"
    };
    static const char *const kDeferredObservedKeys[AR9287FullBringup::kSurveyMaxMismatches] = {
        "Ath9kFullBringupSurveyDeferredObserved0", "Ath9kFullBringupSurveyDeferredObserved1",
        "Ath9kFullBringupSurveyDeferredObserved2", "Ath9kFullBringupSurveyDeferredObserved3",
        "Ath9kFullBringupSurveyDeferredObserved4", "Ath9kFullBringupSurveyDeferredObserved5",
        "Ath9kFullBringupSurveyDeferredObserved6", "Ath9kFullBringupSurveyDeferredObserved7"
    };
    for (size_t i = 0; i < report.surveyDeferredSampleCount; ++i) {
        const auto &m = report.surveyDeferredSamples[i];
        setProperty(kDeferredRowKeys[i], static_cast<UInt64>(m.iniIndex + 1), 16);
        setProperty(kDeferredOffsetKeys[i], static_cast<UInt64>(m.offset), 32);
        setProperty(kDeferredExpectedKeys[i], static_cast<UInt64>(m.expected), 32);
        setProperty(kDeferredObservedKeys[i], static_cast<UInt64>(m.observed), 32);
    }
    if (report.ccaMaskedReadbacks)
        setProperty("Ath9kFullBringupCCARawReadback", static_cast<UInt64>(report.ccaRawReadback), 32);
    if (report.c968DiagnosticCaptured) {
        setProperty("Ath9kFullBringupC968DiagnosticCaptured", true);
        setProperty("Ath9kFullBringupC968ExtraDelayUs",
                    static_cast<UInt64>(AR9287FullBringup::kC968DiagnosticExtraDelayUs), 16);
        setProperty("Ath9kFullBringupC968ExtraReadValid", report.c968ExtraReadValid);
        if (report.c968ExtraReadValid)
            setProperty("Ath9kFullBringupC968ExtraRead",
                        static_cast<UInt64>(report.c968ExtraRead), 32);
        setProperty("Ath9kFullBringupC968PreviousModeOffset",
                    static_cast<UInt64>(AR9287FullBringup::kC968PreviousModeRegister), 32);
        setProperty("Ath9kFullBringupC968PreviousModeValid", report.c968PreviousModeValid);
        if (report.c968PreviousModeValid)
            setProperty("Ath9kFullBringupC968PreviousModeReadback",
                        static_cast<UInt64>(report.c968PreviousMode), 32);
        setProperty("Ath9kFullBringupC968PHYActiveValid", report.c968PHYActiveValid);
        if (report.c968PHYActiveValid)
            setProperty("Ath9kFullBringupC968PHYActiveReadback",
                        static_cast<UInt64>(report.c968PHYActive), 32);
    }
    if (report.failureCaptured) {
        setProperty("Ath9kFullBringupFailStage", AR9287FullBringup::stageName(report.stage));
        setProperty("Ath9kFullBringupFailOffset", static_cast<UInt64>(report.failureOffset), 32);
        setProperty("Ath9kFullBringupFailExpected", static_cast<UInt64>(report.failureExpected), 32);
        setProperty("Ath9kFullBringupFailJournalCount", static_cast<UInt64>(report.failureJournalIndex), 16);
        if (report.failureINIIndex < AR9287INIBulkPlan::kTotalCount) {
            setProperty("Ath9kFullBringupFailINIIndex", static_cast<UInt64>(report.failureINIIndex), 16);
            setProperty("Ath9kFullBringupFailINIRow", static_cast<UInt64>(report.failureINIIndex + 1), 16);
        }
        setProperty("Ath9kFullBringupFailPreviousValid", report.failurePreviousValid);
        if (report.failurePreviousValid)
            setProperty("Ath9kFullBringupFailPrevious", static_cast<UInt64>(report.failurePrevious), 32);
        setProperty("Ath9kFullBringupFailImmediateValid", report.failureImmediateValid);
        if (report.failureImmediateValid) {
            setProperty("Ath9kFullBringupFailReadbackImmediate", static_cast<UInt64>(report.failureImmediate), 32);
            setProperty("Ath9kFullBringupFailDiffImmediate",
                        static_cast<UInt64>(report.failureExpected ^ report.failureImmediate), 32);
            setProperty("Ath9kFullBringupFailMissingBits",
                        static_cast<UInt64>(report.failureExpected & ~report.failureImmediate), 32);
            setProperty("Ath9kFullBringupFailExtraBits",
                        static_cast<UInt64>(report.failureImmediate & ~report.failureExpected), 32);
            setProperty("Ath9kFullBringupFailDelayUs",
                        static_cast<UInt64>(AR9287FullBringup::kDiagnosticReadbackDelayUs), 16);
            setProperty("Ath9kFullBringupFailDelayedValid", report.failureDelayedValid);
            if (report.failureDelayedValid) {
                setProperty("Ath9kFullBringupFailReadbackDelayed", static_cast<UInt64>(report.failureDelayed), 32);
                setProperty("Ath9kFullBringupFailDiffDelayed",
                            static_cast<UInt64>(report.failureExpected ^ report.failureDelayed), 32);
            }
        }
        IOLog("Ath9kMac: experimental bringup FAILURE stage=%s, INI index=%u, offset=0x%08x, expected=0x%08x, previous=%s0x%08x, immediate=%s0x%08x, after-%uus=%s0x%08x (rollback pending)\n",
              AR9287FullBringup::stageName(report.stage),
              static_cast<unsigned>(report.failureINIIndex),
              static_cast<unsigned>(report.failureOffset),
              static_cast<unsigned>(report.failureExpected),
              report.failurePreviousValid ? "" : "unread:",
              static_cast<unsigned>(report.failurePrevious),
              report.failureImmediateValid ? "" : "unread:",
              static_cast<unsigned>(report.failureImmediate),
              static_cast<unsigned>(AR9287FullBringup::kDiagnosticReadbackDelayUs),
              report.failureDelayedValid ? "" : "unread:",
              static_cast<unsigned>(report.failureDelayed));
    }
    if (status != AR9287FullBringup::Result::Complete) {
        if (_fullJournalCount) {
            const bool restored = Ath9kHAL::restoreAR9287(bus, _fullJournal, report);
            setProperty("Ath9kFullBringupRollbackVerified", restored);
            setProperty("Ath9kFullBringupRestoredCount", static_cast<UInt64>(report.restored), 16);
            setProperty("Ath9kFullBringupRestoredWithoutReadback",
                        static_cast<UInt64>(report.restoredUnverified), 16);
            if (report.phyProbeStarted) {
                uint32_t afterRollbackPHY = 0xffffffffU;
                const bool valid = fullRead32(this, AR9287ChannelPlan::kPHYActive,
                                               &afterRollbackPHY);
                setProperty("Ath9kPHYProbePostRollbackActiveValid", valid);
                if (valid)
                    setProperty("Ath9kPHYProbePostRollbackActiveReadback",
                                static_cast<UInt64>(afterRollbackPHY), 32);
                setProperty("Ath9kPHYProbePostRollbackOffVerified",
                            valid && afterRollbackPHY == 0);
                if (!valid || afterRollbackPHY != 0)
                    setProperty("Ath9kPHYProbeRecoveryStatus",
                                "phy-may-still-be-active-power-cycle-and-do-not-retry");
            }
            // Legacy RollbackVerified indicates that all restoration writes
            // passed their *configured* policy, which skips analog and some
            // survey registers. Expose the stricter truth separately.
            setProperty("Ath9kFullBringupRollbackFullyReadbackVerified",
                        restored && report.restoredUnverified == 0);
            setProperty("Ath9kFullBringupRollbackFailureCount",
                        static_cast<UInt64>(report.rollbackFailureCount), 16);
            setProperty("Ath9kFullBringupRollbackWriteFailures",
                        static_cast<UInt64>(report.rollbackWriteFailureCount), 16);
            setProperty("Ath9kFullBringupRollbackReadFailures",
                        static_cast<UInt64>(report.rollbackReadFailureCount), 16);
            setProperty("Ath9kFullBringupRollbackValueMismatches",
                        static_cast<UInt64>(report.rollbackValueMismatchCount), 16);
            setProperty("Ath9kFullBringupRollbackSampleCount",
                        static_cast<UInt64>(report.rollbackSampleCount), 8);
            for (size_t sample = 0; sample < report.rollbackSampleCount; ++sample) {
                const auto &r = report.rollbackSamples[sample];
                char property[90];
#define ATH9K_ROLLBACK_PROPERTY(suffix, value, bits) \
                snprintf(property, sizeof(property), "Ath9kRollbackSample%u" suffix, \
                         static_cast<unsigned>(sample)); \
                setProperty(property, static_cast<UInt64>(value), bits)
                ATH9K_ROLLBACK_PROPERTY("Offset", r.offset, 32);
                ATH9K_ROLLBACK_PROPERTY("Expected", r.expected, 32);
                ATH9K_ROLLBACK_PROPERTY("Observed", r.observed, 32);
                ATH9K_ROLLBACK_PROPERTY("Index", r.journalIndex, 16);
#undef ATH9K_ROLLBACK_PROPERTY
            }
            setProperty("Ath9kFullBringupRollbackFailureCaptured", report.rollbackFailureCaptured);
            if (report.rollbackFailureCaptured) {
                setProperty("Ath9kFullBringupRollbackFailIndex",
                            static_cast<UInt64>(report.rollbackFailureIndex), 16);
                setProperty("Ath9kFullBringupRollbackFailOffset",
                            static_cast<UInt64>(report.rollbackFailureOffset), 32);
                setProperty("Ath9kFullBringupRollbackFailExpected",
                            static_cast<UInt64>(report.rollbackFailureExpected), 32);
                setProperty("Ath9kFullBringupRollbackFailReadValid", report.rollbackFailureObservedValid);
                if (report.rollbackFailureObservedValid)
                    setProperty("Ath9kFullBringupRollbackFailObserved",
                                static_cast<UInt64>(report.rollbackFailureObserved), 32);
                setProperty("Ath9kFullBringupRollbackFailWriteSucceeded",
                            report.rollbackFailureWriteSucceeded);
                setProperty("Ath9kFullBringupRollbackFailReadbackUnverified",
                            report.rollbackFailureUnverified);
                IOLog("Ath9kMac: rollback FAILED at journal index=%u, register=0x%08x, expected=0x%08x, observed=%s0x%08x, restoreWrite=%s\n",
                    static_cast<unsigned>(report.rollbackFailureIndex),
                    static_cast<unsigned>(report.rollbackFailureOffset),
                    static_cast<unsigned>(report.rollbackFailureExpected),
                    report.rollbackFailureObservedValid ? "" : "unread:",
                    static_cast<unsigned>(report.rollbackFailureObserved),
                    report.rollbackFailureWriteSucceeded ? "yes" : "no");
            }
            if (surveyEnabled)
                setProperty("Ath9kFullBringupSurveyStatus", !restored ?
                    "rollback-incomplete" :
                    status == AR9287FullBringup::Result::SurveyComplete ?
                    "survey-complete-restored" :
                    "survey-aborted-restored");
            setProperty("Ath9kFullBringupRollbackUnsafeSnapshotsSkipped",
                        static_cast<UInt64>(report.rollbackUnsafeSnapshotsSkipped), 16);
            _hardwareLifecycle.endDiagnostic(restored);
            setProperty("Ath9kHardwarePhase", Ath9k::phaseName(_hardwareLifecycle.phase()));
            if (!restored) {
                _recoveryUncertain = true;
                setProperty("Ath9kRecoveryState",
                            "unknown-device-state-power-cycle-required");
                setProperty("Ath9kFullBringupRecoveryStatus",
                            "unsafe-snapshot-skip-power-cycle-required");
                IOLog("Ath9kMac: RECOVERY UNCERTAIN: %u opaque MMIO snapshots NOT replayed; cold power cycle required before retry\n",
                      static_cast<unsigned>(report.rollbackUnsafeSnapshotsSkipped));
            } else {
                _fullJournalCount = 0;
                setProperty("Ath9kRecoveryState", "verified-digital-only");
            }
        }
        // Preserve the original error and failure stage even if rollback fails.
        setProperty("Ath9kFullBringupStatus", AR9287FullBringup::resultName(status));
        if (!_fullJournalCount) {
            IOFree(_fullJournal, sizeof(AR9287FullBringup::JournalEntry) *
                                 AR9287FullBringup::kJournalCapacity);
            _fullJournal = nullptr;
            _fullSurveyEnabled = false;
        }
    } else {
        setProperty("Ath9kFullBringupStatus", AR9287FullBringup::resultName(status));
        setProperty("Ath9kFullBringupSynthValue", static_cast<UInt64>(report.synthesizerValue), 32);
        setProperty("Ath9kINIBulkWritesEnabled", true);
        setProperty("Ath9kINIBulkRegistersWritten", true);
        setProperty("Ath9kINIRegistersWritten", true);
        setProperty("Ath9kPHYRegistersWritten", true);
        setProperty("Ath9kPHYWriteStatus", "integrated-phy-select-programmed");
        setProperty("Ath9kPHYWriteTouched", true);
        setProperty("Ath9kADDACStatus", "integrated-adc-selector-transition-complete");
        setProperty("Ath9kADDACTouched", true);
        setProperty("Ath9kINIModeStatus", "integrated-full-ini-programmed");
        setProperty("Ath9kChainmaskConfigured", true);
        setProperty("Ath9kChainmaskStatus", "integrated-2x2-configured-until-stop");
        setProperty("Ath9kChannelSynthProgrammed", true);
        setProperty("Ath9kChannelPlanStatus", "channel-2g-ht20-synth-register-programmed");
        setProperty("Ath9kSynthReadinessStatus", "synth-register-written-rf-calibration-not-done");
        setProperty("Ath9kSynthWritesEnabled", true);
        setProperty("Ath9kPHYBringupWritesEnabled", true);
        setProperty("Ath9kPHYMode", "2g-ht20-programmed-phy-off");
    }
    // These stay false even after a successful 714-row transaction.
    setProperty("Ath9kHardwareInitialized", false);
    setProperty("Ath9kPHYInitialized", false);
    setProperty("Ath9kPHYBringupActivated", false);
    setProperty("Ath9kFullBringupTXAllowed", false);
    IOLog("Ath9kMac: full experimental register bringup: %s at %s (%u INI, %u chains, synth=%u), PHY-probe=%s, PHY-off-verified=%s, TX/DMA OFF\n",
          AR9287FullBringup::resultName(status),
          AR9287FullBringup::stageName(report.stage),
          static_cast<unsigned>(report.iniWritten),
          static_cast<unsigned>(report.chainWritten),
          static_cast<unsigned>(report.synthesizerWritten),
          report.phyProbeStarted ? "started" : "not-started",
          report.phyProbeStarted && report.phyProbeOffVerified ? "yes" : "no-or-not-tested");
}

