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

// Initial PCI/RF preflight and startup; single PCI owner.
namespace {

void ath9kMMIOBarrier()
{
    OSSynchronizeIO();
}

} // namespace

void Ath9kPCIDevice::inspectBAR0()
{
    // A failed diagnostic must not regress PCI device identification.
    setProperty("Ath9kBAR0Mapped", false);
    setProperty("Ath9kSiliconRevisionValid", false);
    setProperty("Ath9kBAR0Status", "not-inspected");
    setProperty("Ath9kEEPROMStatus", "not-read");
    setProperty("Ath9kBoardValuesPlanStatus", "not-decoded");
    setProperty("Ath9kOLCPlanStatus", "not-inspected");
    setProperty("Ath9kRXPreflightStatus", "unavailable");
    setProperty("Ath9kRXPreflightPowerState", "rtc-not-confirmed");
    setProperty("Ath9kRXPreflightRegisterValuesValid", false);
    setProperty("Ath9kRXPoweredStatus", "not-requested");
    setProperty("Ath9kRXPoweredRegisterValuesValid", false);
    setProperty("Ath9kAGCCalibrationStatus", "waiting-for-rf-and-board");
    setProperty("Ath9kAGCControlOffset", static_cast<UInt64>(Ath9k::AR9002CalibrationPlan::kAGCControl), 32);
    setProperty("Ath9kAGCPollTimeoutUs", static_cast<UInt64>(Ath9k::AR9002CalibrationPlan::kAGCPollTimeoutUs), 32);
    setProperty("Ath9kAGCCalibrationPlanReadOnly", true);
    setProperty("Ath9kAGCCompletionRequires", "agc-then-pa-nf-and-iq");
    setProperty("Ath9kRXPreflightMMIOPoisonPolicy",
                "deadbeef-ffffffff-baadf00d-feeefeee");
    setProperty("Ath9kEEPROMChecksumValid", false);
    setProperty("Ath9kCalibrationStatus", "not-decoded");
    setProperty("Ath9kAR9002PreflightStatus", "not-inspected");
    setProperty("Ath9kAR9002WarmResetExecuted", false);
    setProperty("Ath9kAR9002PLLProgrammed", false);
    const bool pllEnabled = fullBringupEnabled() ||
        getProperty("Ath9kExperimentalPLL") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalAR9287Stage1") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalAR9287INI") == kOSBooleanTrue;
    setProperty("Ath9kAR9002PLLTestEnabled", pllEnabled);
    setProperty("Ath9kAR9002PLLStatus", pllEnabled ? "awaiting-warm-reset" : "disabled");
    setProperty("Ath9kAR9002PLLStage", "not-started");
    setProperty("Ath9kAR9002PLLRestored", false);
    setProperty("Ath9kPHYStatus", "awaiting-verified-pll");
    setProperty("Ath9kPHYInitialized", false);
    setProperty("Ath9kPHYRegistersWritten", false);
    const bool phyEnabled = getProperty("Ath9kExperimentalPHY") == kOSBooleanTrue;
    setProperty("Ath9kPHYWriteTestEnabled", phyEnabled);
    setProperty("Ath9kPHYWriteStatus", phyEnabled ? "awaiting-ini-preflight" : "disabled");
    setProperty("Ath9kPHYWriteStage", "not-started");
    setProperty("Ath9kPHYWriteTouched", false);
    setProperty("Ath9kPHYWriteAccepted", false);
    setProperty("Ath9kPHYWriteRestored", false);
    setProperty("Ath9kPHYWriteRegisterOffset", static_cast<UInt64>(Ath9k::AR9287PHYWrite::kPHYBase), 32);
    setProperty("Ath9kPHYWriteExpected", static_cast<UInt64>(Ath9k::AR9287PHYWrite::kPHYSelectValue), 32);
    const bool addacEnabled = getProperty("Ath9kExperimentalADDAC") == kOSBooleanTrue;
    setProperty("Ath9kADDACTestEnabled", addacEnabled);
    setProperty("Ath9kADDACStatus", addacEnabled ? "awaiting-phy-write" : "disabled");
    setProperty("Ath9kADDACStage", "not-started");
    setProperty("Ath9kADDACTouched", false);
    setProperty("Ath9kADDACWriteAccepted", false);
    setProperty("Ath9kADDACRestored", false);
    setProperty("Ath9kADDACNoLegacyTable", true);
    setProperty("Ath9kADDACSelectorOffset", static_cast<UInt64>(Ath9k::AR9287ADDAC::kADCSerialControl), 32);
    const bool iniModeEnabled = getProperty("Ath9kExperimentalINIMode") == kOSBooleanTrue;
    setProperty("Ath9kINIModeTestEnabled", iniModeEnabled);
    setProperty("Ath9kINIModeStatus", iniModeEnabled ? "awaiting-addac-restore" : "disabled");
    setProperty("Ath9kINIModeStage", "not-started");
    setProperty("Ath9kINIModeTouched", false);
    setProperty("Ath9kINIModeRestored", false);
    setProperty("Ath9kINIModeWrittenCount", static_cast<UInt64>(0), 8);
    setProperty("Ath9kINIModeRowCount", static_cast<UInt64>(Ath9k::AR9287INIModeWrite::kBasicSampleCount), 8);
    const bool iniExtendedEnabled = getProperty("Ath9kExperimentalINIExtended") == kOSBooleanTrue;
    setProperty("Ath9kINIExtendedTestEnabled", iniExtendedEnabled);
    setProperty("Ath9kINIExtendedStatus", iniExtendedEnabled ? "awaiting-basic-ini-restore" : "disabled");
    setProperty("Ath9kINIExtendedStage", "not-started");
    setProperty("Ath9kINIExtendedTouched", false);
    setProperty("Ath9kINIExtendedRestored", false);
    setProperty("Ath9kINIExtendedWrittenCount", static_cast<UInt64>(0), 8);
    setProperty("Ath9kINIExtendedRowCount", static_cast<UInt64>(Ath9k::AR9287INIModeWrite::kExtendedSampleCount), 8);
    const bool iniDigitalEnabled = getProperty("Ath9kExperimentalINIDigital") == kOSBooleanTrue;
    setProperty("Ath9kINIDigitalTestEnabled", iniDigitalEnabled);
    setProperty("Ath9kINIDigitalStatus", iniDigitalEnabled ? "awaiting-extended-ini-restore" : "disabled");
    setProperty("Ath9kINIDigitalStage", "not-started");
    setProperty("Ath9kINIDigitalTouched", false);
    setProperty("Ath9kINIDigitalRestored", false);
    setProperty("Ath9kINIDigitalWrittenCount", static_cast<UInt64>(0), 8);
    setProperty("Ath9kINIDigitalRowCount", static_cast<UInt64>(Ath9k::AR9287INIModeWrite::kIncrementalSampleCount), 8);
    setProperty("Ath9kINIDigitalNewRows", static_cast<UInt64>(3), 8);
    const bool chainEnabled = getProperty("Ath9kExperimentalChainmask") == kOSBooleanTrue;
    setProperty("Ath9kChainmaskTestEnabled", chainEnabled);
    setProperty("Ath9kChainmaskStatus", chainEnabled ? "awaiting-nine-ini-restore" : "disabled");
    setProperty("Ath9kChainmaskStage", "not-started");
    setProperty("Ath9kChainmaskTouched", false);
    setProperty("Ath9kChainmaskRestored", false);
    setProperty("Ath9kChainmaskWrittenCount", static_cast<UInt64>(0), 8);
    setProperty("Ath9kChainmaskTarget", static_cast<UInt64>(Ath9k::AR9287ChainmaskTest::kMask2x2), 8);
    setProperty("Ath9kChainmaskConfigured", false);
    setProperty("Ath9kSynthReadinessStatus", "blocked-until-full-ini-and-rf-calibration");
    setProperty("Ath9kSynthWritesEnabled", false);
    setProperty("Ath9kPHYModeTable", "ar9287Modes_9287_1_1");
    setProperty("Ath9kPHYMode", "2g-ht20-read-only");
    setProperty("Ath9kPHYModeColumn", static_cast<UInt64>(Ath9k::AR9287PHYPlan::kLinux2GHT20Column), 8);
    setProperty("Ath9kPHYModeRowCount", static_cast<UInt64>(Ath9k::AR9287PHYPlan::kModeRowCount), 16);
    setProperty("Ath9kPHYModeFingerprint", static_cast<UInt64>(Ath9k::AR9287PHYPlan::modeFingerprint()), 64);
    setProperty("Ath9kINIStatus", "awaiting-phy-preflight");
    setProperty("Ath9kINIRegistersWritten", false);
    setProperty("Ath9kINIBulkPlanStatus", "awaiting-ini-preflight");
    setProperty("Ath9kINIBulkWritesEnabled", false);
    setProperty("Ath9kINIBulkRegistersWritten", false);
    setProperty("Ath9kINIBulkPlanRows", static_cast<UInt64>(0), 16);
    setProperty("Ath9kChannelPlanStatus", "awaiting-ini-preflight");
    setProperty("Ath9kChannelPlanned", false);
    setProperty("Ath9kChannelSynthProgrammed", false);
    setProperty("Ath9kChannelTXAllowed", false);
    setProperty("Ath9kRFBoardPlanStatus", "awaiting-calibration-data");
    setProperty("Ath9kRFBoardProgrammed", false);
    setProperty("Ath9kRFPowerProgrammed", false);
    setProperty("Ath9kRFRegulatoryPolicyReady", false);
    setProperty("Ath9kPHYBringupPlanStatus", "awaiting-ini-preflight");
    setProperty("Ath9kPHYBringupStages", static_cast<UInt64>(0), 8);
    setProperty("Ath9kPHYBringupWritesEnabled", false);
    setProperty("Ath9kPHYBringupActivated", false);
    setProperty("Ath9kPHYBringupTXAllowed", false);
    setProperty("Ath9kFullBringupEnabled", fullBringupEnabled());
    setProperty("Ath9kFullBringupStatus", fullBringupEnabled() ? "awaiting-verified-rtc-pll-and-ini" : "disabled");
    setProperty("Ath9kFullBringupStage", "not-started");
    setProperty("Ath9kFullBringupINIRowsWritten", static_cast<UInt64>(0), 16);
    setProperty("Ath9kFullBringupChainWrites", static_cast<UInt64>(0), 8);
    setProperty("Ath9kFullBringupSynthProgrammed", false);
    setProperty("Ath9kFullBringupRollbackVerified", false);
    setProperty("Ath9kFullBringupTXAllowed", false);
    setProperty("Ath9kINICommonRows", static_cast<UInt64>(Ath9k::AR9287INI::kCommonRowCount), 16);
    setProperty("Ath9kINIRXGainRows", static_cast<UInt64>(Ath9k::AR9287INI::kRXGainRowCount), 16);
    setProperty("Ath9kINITXGainRows", static_cast<UInt64>(Ath9k::AR9287INI::kTXGainRowCount), 16);
    setProperty("Ath9kININormalCCKRows",
                static_cast<UInt64>(sizeof(Ath9k::AR9287PHYPlan::kNormalCCKFIR) /
                                    sizeof(Ath9k::AR9287PHYPlan::kNormalCCKFIR[0])), 8);
    setProperty("Ath9kINIJapanCCKRows", static_cast<UInt64>(Ath9k::AR9287INI::kJapanCCKRowCount), 8);
    setProperty("Ath9kINICommonFingerprint", static_cast<UInt64>(Ath9k::INI::fingerprint(Ath9k::AR9287INI::kCommon)), 64);
    setProperty("Ath9kINIRXGainFingerprint", static_cast<UInt64>(Ath9k::INI::fingerprint(Ath9k::AR9287INI::kRXGain)), 64);
    setProperty("Ath9kINITXGainFingerprint", static_cast<UInt64>(Ath9k::INI::fingerprint(Ath9k::AR9287INI::kTXGain)), 64);
    setProperty("Ath9kAR9002PowerOnStatus", "disabled");
    setProperty("Ath9kAR9002PowerOnStage", "not-started");
    setProperty("Ath9kAR9002PowerOnTouched", false);
    const bool warmEnabled = fullBringupEnabled() ||
        getProperty("Ath9kExperimentalWarmReset") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalAR9287Stage1") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalAR9287INI") == kOSBooleanTrue;
    setProperty("Ath9kAR9002WarmResetTestEnabled", warmEnabled);
    setProperty("Ath9kAR9002WarmResetStatus", warmEnabled ? "awaiting-rtc-power-on" : "disabled");
    setProperty("Ath9kAR9002WarmResetStage", "not-started");
    setProperty("Ath9kAR9002WarmResetTouched", false);

    if (!_pci || !Ath9k::ar9287Station(_chip)) {
        setProperty("Ath9kBAR0Status", "no-model-register-layout");
        return;
    }

    const UInt16 command = _pci->configRead16(kIOPCIConfigCommand);
    const UInt32 bar0 = _pci->configRead32(kIOPCIConfigBaseAddress0);
    const bool memoryWasEnabled = (command & 0x0002U) != 0;
    setProperty("Ath9kPCIMemoryWasEnabled", memoryWasEnabled);
    setProperty("Ath9kPCIMemoryEnabled", memoryWasEnabled);
    setProperty("Ath9kPCIMemoryEnabledByDriver", false);
    setProperty("Ath9kPCIBusMasterEnabled", (command & 0x0004U) != 0);

    if (bar0 == 0 || bar0 == 0xffffffffU || (bar0 & 1U) != 0) {
        setProperty("Ath9kBAR0Status", "invalid-memory-bar");
        IOLog("Ath9kMac: BAR0 absent or not a memory aperture (%08x)\n", bar0);
        return;
    }

    if (!memoryWasEnabled) {
        // The provider is open and BAR0 is a valid memory resource. Change
        // only PCI Command bit 1 using IOPCIFamily's dedicated API; remember
        // the previous state so stop() can restore it after unmapping BAR0.
        _previousPCIMemoryEnable = _pci->setMemoryEnable(true);
        _restorePCIMemory = true;

        const UInt16 enabledCommand = _pci->configRead16(kIOPCIConfigCommand);
        const bool memoryIsEnabled = (enabledCommand & 0x0002U) != 0;
        setProperty("Ath9kPCIMemoryEnabled", memoryIsEnabled);
        setProperty("Ath9kPCIMemoryEnabledByDriver", memoryIsEnabled);
        setProperty("Ath9kPCIBusMasterEnabled", (enabledCommand & 0x0004U) != 0);

        if (!memoryIsEnabled) {
            setProperty("Ath9kBAR0Status", "pci-memory-decode-enable-failed");
            IOLog("Ath9kMac: PCI memory decode did not enable, BAR0 access skipped\n");
            return;
        }
        IOLog("Ath9kMac: enabled PCI memory decode for BAR0 inspection; original state will be restored on stop\n");
    }

    _bar0Map = _pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0,
                                                  kIOMapReadOnly);
    if (!_bar0Map) {
        setProperty("Ath9kBAR0Status", "map-failed");
        IOLog("Ath9kMac: read-only BAR0 mapping failed\n");
        return;
    }

    const uint64_t length = static_cast<uint64_t>(_bar0Map->getLength());
    const auto address = _bar0Map->getVirtualAddress();
    setProperty("Ath9kBAR0Length", static_cast<UInt64>(length), 64);

    if (!address || !Ath9k::ReadOnlyMMIO::valid32(length, Ath9k::kAR9287SREVOffset)) {
        setProperty("Ath9kBAR0Status", "invalid-register-window");
        IOLog("Ath9kMac: BAR0 window is missing or too small (%llu bytes)\n",
              static_cast<unsigned long long>(length));
        unmapBAR0();
        return;
    }

    _registers.attach(reinterpret_cast<volatile void *>(address), length,
                      ath9kMMIOBarrier);
    setProperty("Ath9kBAR0Mapped", true);
    UInt32 raw = 0;
    if (!_registers.read32(Ath9k::kAR9287SREVOffset, raw)) {
        setProperty("Ath9kBAR0Status", "srev-read-unavailable");
        return;
    }

    setProperty("Ath9kSREVOffset", static_cast<UInt64>(Ath9k::kAR9287SREVOffset), 32);
    setProperty("Ath9kSREVRaw", static_cast<UInt64>(raw), 32);
    const Ath9k::SiliconRevision silicon = Ath9k::decodeSREV(raw);

    if (!silicon.valid) {
        setProperty("Ath9kBAR0Status", "srev-invalid");
        IOLog("Ath9kMac: invalid AR_SREV read (%08x)\n", raw);
        return;
    }

    setProperty("Ath9kMACVersion", static_cast<UInt64>(silicon.macVersion), 16);
    setProperty("Ath9kMACRevision", static_cast<UInt64>(silicon.macRevision), 8);
    setProperty("Ath9kSREVExtendedFormat", silicon.extended);

    const bool conventionalPCI=!_chip->pcie;
    const auto range=Ath9k::stationRevisionRange(*_chip);
    const bool expected = Ath9k::isAR9287(silicon)&&silicon.macRevision>=range.minimum&&
        silicon.macRevision<=range.maximum&&bool(raw&0x2000U)==conventionalPCI&&
        (!conventionalPCI||!_pci->findPCICapability(kIOPCIPCIExpressCapability));
    setProperty("Ath9kSiliconRevisionValid", expected);
    setProperty("Ath9kBAR0Status", expected ? "srev-verified-ar9287" : "srev-unexpected-model");
    IOLog("Ath9kMac: AR_SREV=%08x MAC version=%04x revision=%u (%s)\n",
          raw, silicon.macVersion, silicon.macRevision,
          expected ? "AR9287 verified" : "unexpected silicon revision");
    if (expected) {
        inspectAR9287EEPROM();
        inspectAR9002RXBaseline(false);
        inspectAR9002Reset(silicon);
        maybeTestPowerOn(silicon);
        publishAR9287StageStatus();
    }
}


bool Ath9kPCIDevice::rxSurveyRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    return device && value && device->_registers.read32(offset, *value);
}

bool Ath9kPCIDevice::inspectAR9002RXBaseline(bool rtcPowered)
{
    // Two separate snapshots: pre-power diagnostic and post-RTC diagnostic.
    // The first is NOT an operational test. The second is only attempted after
    // a gated, successful RTC power-on, never implicitly at driver attach.
    const char *prefix = rtcPowered ? "Ath9kRXPowered" : "Ath9kRXPreflight";
    Ath9k::AR9002RXPreflight::Report report;
    const auto status = Ath9k::AR9002RXPreflight::inspect(
        rxSurveyRead32, this, rtcPowered, report);
    char key[96];
    snprintf(key, sizeof(key), "%sStatus", prefix);
    setProperty(key, Ath9k::AR9002RXPreflight::statusName(status));
    snprintf(key, sizeof(key), "%sPowerState", prefix);
    setProperty(key, rtcPowered ? "rtc-on-confirmed" : "rtc-not-confirmed");
    snprintf(key, sizeof(key), "%sReadCount", prefix);
    setProperty(key, static_cast<UInt64>(report.reads), 8);
    snprintf(key, sizeof(key), "%sInvalidCount", prefix);
    setProperty(key, static_cast<UInt64>(report.invalid), 8);
    snprintf(key, sizeof(key), "%sRegisterValuesValid", prefix);
    setProperty(key, rtcPowered &&
                Ath9k::AR9002RXPreflight::reliablePoweredSample(report));
    if (status == Ath9k::AR9002RXPreflight::Status::MMIOReadFailed) {
        snprintf(key, sizeof(key), "%sFailedOffset", prefix);
        setProperty(key, static_cast<UInt64>(report.failureOffset), 32);
    }
    for (size_t i = 0; i < report.reads; ++i) {
        snprintf(key, sizeof(key), "%s%s", prefix,
                 Ath9k::AR9002RXPreflight::kRegisters[i].name);
        // 64-bit OSNumber avoids IORegistry's signed 32-bit display of
        // poison value 0xDEADBEEF as 0xFFFFFFFFDEADBEEF.
        setProperty(key, static_cast<UInt64>(report.raw[i]), 64);
        snprintf(key, sizeof(key), "%s%sValid", prefix,
                 Ath9k::AR9002RXPreflight::kRegisters[i].name);
        setProperty(key, report.valid[i]);
    }
    IOLog("Ath9kMac: RX %s read-only survey: %s (%u reads, %u suspicious), DMA disabled\n",
          rtcPowered ? "after RTC-on" : "before RTC-on",
          Ath9k::AR9002RXPreflight::statusName(status), report.reads, report.invalid);
    return Ath9k::AR9002RXPreflight::reliablePoweredSample(report);
}

void Ath9kPCIDevice::inspectAR9002Reset(const Ath9k::SiliconRevision &silicon)
{
    Ath9k::AR9002Reset::Survey survey;
    const auto status = Ath9k::AR9002Reset::inspect(_registers, silicon, survey);
    setProperty("Ath9kAR9002PreflightStatus",
                Ath9k::AR9002Reset::surveyStatusName(status));
    setProperty("Ath9kAR9002PLL2GPlanned",
                static_cast<UInt64>(Ath9k::AR9002Reset::kPll2G20), 32);
    setProperty("Ath9kAR9002WarmResetPlanSteps",
                static_cast<UInt64>(Ath9k::AR9002Reset::kWarmMacResetStepCount), 8);
    if (survey.statusRead) {
        setProperty("Ath9kAR9002RTCStatusRaw", static_cast<UInt64>(survey.rtcStatus), 32);
        setProperty("Ath9kAR9002RTCState", Ath9k::AR9002Reset::rtcStateName(survey.rtcStatus));
    }
    if (survey.registersRead) {
        setProperty("Ath9kAR9002RTCResetControlRaw", static_cast<UInt64>(survey.resetControl), 32);
        setProperty("Ath9kAR9002RTCResetRaw", static_cast<UInt64>(survey.rtcReset), 32);
        setProperty("Ath9kAR9002RTCForceWakeRaw", static_cast<UInt64>(survey.forceWake), 32);
        setProperty("Ath9kAR9002HostResetRaw", static_cast<UInt64>(survey.hostReset), 32);
        setProperty("Ath9kAR9002PLLControlRaw", static_cast<UInt64>(survey.pllControl), 32);
        setProperty("Ath9kAR9002PLLMatchesPlanned2G", survey.pllMatchesDefault2G);
    }
    IOLog("Ath9kMac: AR9002 RTC/PLL preflight: %s\n",
          Ath9k::AR9002Reset::surveyStatusName(status));
}

bool Ath9kPCIDevice::powerRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || !value ||
        !Ath9k::AR9002PLL::allowedRead(offset))
        return false;
    const uint64_t length = device->_powerMap->getLength();
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(length, offset))
        return false;
    const volatile uint32_t *registerAddress = reinterpret_cast<const volatile uint32_t *>(
        address + offset);
    OSSynchronizeIO();
    *value = *registerAddress;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::powerWrite32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap ||
        !(Ath9k::AR9002PowerOn::allowedWrite(offset, value) ||
          Ath9k::AR9002WarmReset::allowedWrite(offset, value) ||
          Ath9k::AR9002PLL::allowedWrite(offset, value) ||
          (device->_pllRestoreArmed &&
           ((offset == Ath9k::AR9002Reset::kRTCPLLControl &&
             value == device->_pllPreviousControl) ||
            (offset == Ath9k::AR9002PLL::kRTCSleepClock &&
             value == device->_pllPreviousClock)))))
        return false;
    const uint64_t length = device->_powerMap->getLength();
    const auto address = device->_powerMap->getVirtualAddress();
    if (!address || !Ath9k::ReadOnlyMMIO::valid32(length, offset))
        return false;
    volatile uint32_t *registerAddress = reinterpret_cast<volatile uint32_t *>(
        address + offset);
    OSSynchronizeIO();
    *registerAddress = value;
    OSSynchronizeIO();
    return true;
}

bool Ath9kPCIDevice::pllArmRestore(void *owner, uint32_t pll, uint32_t clock)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_powerMap || device->_pllRestoreArmed ||
        pll == 0xffffffffU || clock == 0xffffffffU)
        return false;
    device->_pllPreviousControl = pll;
    device->_pllPreviousClock = clock;
    device->_pllRestoreArmed = true;
    return true;
}

bool Ath9kPCIDevice::pllRestore32(void *owner, uint32_t offset, uint32_t value)
{
    Ath9kPCIDevice *device = static_cast<Ath9kPCIDevice *>(owner);
    if (!device || !device->_pllRestoreArmed ||
        !((offset == Ath9k::AR9002Reset::kRTCPLLControl &&
           value == device->_pllPreviousControl) ||
          (offset == Ath9k::AR9002PLL::kRTCSleepClock &&
           value == device->_pllPreviousClock)))
        return false;
    return powerWrite32(owner, offset, value);
}

void Ath9kPCIDevice::powerDelay(void *, uint32_t microseconds)
{
    IODelay(microseconds);
}

void Ath9kPCIDevice::maybeTestPowerOn(const Ath9k::SiliconRevision &silicon)
{
    using namespace Ath9k;
    const bool staged = getProperty("Ath9kExperimentalAR9287Stage1") == kOSBooleanTrue;
    const bool integrated = getProperty("Ath9kExperimentalAR9287INI") == kOSBooleanTrue;
    const bool integratedPHY = getProperty("Ath9kExperimentalAR9287PHYAfterINI") == kOSBooleanTrue;
    const bool integratedCal = getProperty("Ath9kExperimentalAR9287CalibrateAfterINI") == kOSBooleanTrue;
    // The new RTC/reset/PLL path must never be combined with the old
    // INI Survey/FullBringup or any other independently armed PHY test.
    const bool legacyConflict = fullBringupEnabled() ||
        getProperty("Ath9kExperimentalINISurvey") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalPHYProbe") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalPHY") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalADDAC") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalINIMode") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalINIExtended") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalINIDigital") == kOSBooleanTrue ||
        getProperty("Ath9kExperimentalChainmask") == kOSBooleanTrue;
    if ((staged && (legacyConflict || integrated)) ||
        (integrated && legacyConflict) || (integratedPHY && !integrated) ||
        (integratedCal && (!integratedPHY || !integrated))) {
        setProperty("Ath9kAR9287Stage1Status", "conflicting-experiment-flags");
        setProperty("Ath9kIntegratedINIStatus", "conflicting-or-missing-experiment-flag");
        return;
    }
    const bool enabled = staged || integrated || fullBringupEnabled() ||
        getProperty("Ath9kExperimentalPowerOn") == kOSBooleanTrue;
    setProperty("Ath9kAR9002PowerOnTestEnabled", enabled);
    if (!enabled) {
        IOLog("Ath9kMac: experimental AR9287 power-on is disabled in Info.plist\n");
        return;
    }
    const OSString *eepromStatus = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    if (!_pci || !Ath9k::ar9287Station(_chip) ||
        !isAR9287(silicon) || !eepromStatus ||
        !eepromStatus->isEqualTo("validated")) {
        setProperty("Ath9kAR9002PowerOnStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kAR9002PowerOnStatus", "pci-state-ineligible");
        IOLog("Ath9kMac: power-on refused: PCI memory must be on and bus master off\n");
        return;
    }

    // Keep the established read-only BAR0 mapping for diagnostics. Request a
    // separate writable mapping only after identity/EEPROM/PCI gates pass.
    _powerMap = _pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0, kIOMapAnywhere);
    if (!_powerMap || !_powerMap->getVirtualAddress() ||
        !ReadOnlyMMIO::valid32(_powerMap->getLength(), AR9002Reset::kRTCForceWake)) {
        setProperty("Ath9kAR9002PowerOnStatus", "writable-map-unavailable");
        releasePowerOn();
        return;
    }

    const AR9002PowerOn::Bus bus = {
        this, powerRead32, powerWrite32, powerDelay
    };
    AR9002PowerOn::Report report;
    const auto result = AR9002PowerOn::powerOn(bus, report);
    _powerOnTouched = report.touched;
    setProperty("Ath9kAR9002PowerOnStatus", AR9002PowerOn::resultName(result));
    setProperty("Ath9kAR9002PowerOnStage", AR9002PowerOn::stageName(report.stage));
    setProperty("Ath9kAR9002PowerOnTouched", report.touched);
    setProperty("Ath9kAR9002PowerOnPolls", static_cast<UInt64>(report.polls), 32);
    if (report.initialRead)
        setProperty("Ath9kAR9002PowerOnInitialRTC", static_cast<UInt64>(report.initialRTC), 32);
    if (report.finalRead)
        setProperty("Ath9kAR9002PowerOnFinalRTC", static_cast<UInt64>(report.finalRTC), 32);
    IOLog("Ath9kMac: AR9287 power-on %s (stage=%s, writes=%s, polls=%u)\n",
          AR9002PowerOn::resultName(result),
          AR9002PowerOn::stageName(report.stage),
          report.touched ? "yes" : "no", static_cast<unsigned>(report.polls));

    if (result == AR9002PowerOn::Result::PoweredOn ||
        (result == AR9002PowerOn::Result::AlreadyAwake && integrated)) {
        // The integrated opt-in also authorizes reset of an already awake
        // device. WarmReset forces wake and verifies reset control itself.
        // Do not pretend we performed the initial power-on transition.
        _initialRTCAwake = result == AR9002PowerOn::Result::AlreadyAwake;
        setProperty("Ath9kInitialRTCAwake", _initialRTCAwake);
        // Keep the 0.0.9 RTC success visible and provide an independently
        // gated second test. Both tests leave PHY, DMA and TX disabled.
        inspectAR9002Reset(silicon);
        if (!inspectAR9002RXBaseline(true)) {
            setProperty("Ath9kAR9002WarmResetStatus", "blocked-unreliable-powered-rx-mmio");
            IOLog("Ath9kMac: RX MMIO after RTC-on unreliable; warm reset not attempted\n");
            // Teardown on the existing guarded path; never enter further
            // experimental writes after apparently invalid MMIO reads.
            releasePowerOn();
            return;
        }
        maybeTestWarmReset(silicon);
        if (_initialRTCAwake && !_integratedAsyncPending) {
            // A reset of an initially awake device has no reliable inverse,
            // including if preparation was blocked after the reset.
            _recoveryUncertain = true;
            _hardwareLifecycle.recoveryUncertain();
            setProperty("Ath9kRecoveryState", "initially-awake-reset-power-cycle-required");
        }
        return;
    }
    if (_powerOnTouched) {
        AR9002PowerOn::Report restore;
        const auto restored = AR9002PowerOn::shutdown(bus, restore);
        setProperty("Ath9kAR9002PowerOnRollbackStatus",
                    AR9002PowerOn::resultName(restored));
        if (restored == AR9002PowerOn::Result::ShutDown)
            _powerOnTouched = false;
    }
    if (!_powerOnTouched)
        releasePowerOn();
}

void Ath9kPCIDevice::maybeTestWarmReset(const Ath9k::SiliconRevision &silicon)
{
    using namespace Ath9k;
    if (!fullBringupEnabled() &&
        getProperty("Ath9kExperimentalAR9287Stage1") != kOSBooleanTrue &&
        getProperty("Ath9kExperimentalAR9287INI") != kOSBooleanTrue &&
        getProperty("Ath9kExperimentalWarmReset") != kOSBooleanTrue)
        return;

    const OSString *eepromStatus = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    if (!_powerMap || (!_powerOnTouched && !_initialRTCAwake) || !_pci || !_chip ||
        !Ath9k::ar9287Station(_chip) || !isAR9287(silicon) ||
        !eepromStatus || !eepromStatus->isEqualTo("validated")) {
        setProperty("Ath9kAR9002WarmResetStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kAR9002WarmResetStatus", "pci-state-ineligible");
        return;
    }

    const AR9002WarmReset::Bus bus = {
        this, powerRead32, powerWrite32, powerDelay
    };
    AR9002WarmReset::Report report;
    const auto result = AR9002WarmReset::run(bus, report);
    setProperty("Ath9kAR9002WarmResetStatus", AR9002WarmReset::resultName(result));
    setProperty("Ath9kAR9002WarmResetStage", AR9002WarmReset::stageName(report.stage));
    setProperty("Ath9kAR9002WarmResetTouched", report.touched);
    setProperty("Ath9kAR9002WarmResetPolls", static_cast<UInt64>(report.polls), 32);
    if (report.initialRead) {
        setProperty("Ath9kAR9002WarmResetInitialRTC", static_cast<UInt64>(report.initialRTC), 32);
        setProperty("Ath9kAR9002WarmResetInitialControl", static_cast<UInt64>(report.initialControl), 32);
        setProperty("Ath9kAR9002WarmResetInitialHost", static_cast<UInt64>(report.initialHost), 32);
    }
    if (report.syncRead)
        setProperty("Ath9kAR9002WarmResetSyncCause", static_cast<UInt64>(report.syncCause), 32);
    if (report.finalRead)
        setProperty("Ath9kAR9002WarmResetFinalControl", static_cast<UInt64>(report.finalControl), 32);
    if (result == AR9002WarmReset::Result::Complete)
        setProperty("Ath9kAR9002WarmResetFinalRTC", static_cast<UInt64>(report.finalRTC), 32);
    setProperty("Ath9kAR9002WarmResetExecuted", result == AR9002WarmReset::Result::Complete);
    IOLog("Ath9kMac: AR9287 warm MAC reset %s (stage=%s, writes=%s, polls=%u)\n",
          AR9002WarmReset::resultName(result),
          AR9002WarmReset::stageName(report.stage),
          report.touched ? "yes" : "no", static_cast<unsigned>(report.polls));

    if (result != AR9002WarmReset::Result::Complete && report.touched) {
        AR9002WarmReset::Report cleanup;
        const auto cleanupResult = AR9002WarmReset::cleanup(bus, cleanup);
        setProperty("Ath9kAR9002WarmResetCleanupStatus",
                    AR9002WarmReset::resultName(cleanupResult));
        IOLog("Ath9kMac: AR9287 warm reset cleanup: %s\n",
              AR9002WarmReset::resultName(cleanupResult));
    }
    // Preserve RTC state and read diagnostics after reset, even on failure.
    inspectAR9002Reset(silicon);
    if (result == AR9002WarmReset::Result::Complete)
        maybeTestPLL(silicon);
}

void Ath9kPCIDevice::maybeTestPLL(const Ath9k::SiliconRevision &silicon)
{
    using namespace Ath9k;
    if (!fullBringupEnabled() &&
        getProperty("Ath9kExperimentalAR9287Stage1") != kOSBooleanTrue &&
        getProperty("Ath9kExperimentalAR9287INI") != kOSBooleanTrue &&
        getProperty("Ath9kExperimentalPLL") != kOSBooleanTrue)
        return;

    const OSString *eepromStatus = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *warmStatus = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    if (!_powerMap || (!_powerOnTouched && !_initialRTCAwake) || !_pci || !_chip ||
        !Ath9k::ar9287Station(_chip) || !isAR9287(silicon) ||
        !eepromStatus || !eepromStatus->isEqualTo("validated") ||
        !warmStatus || !warmStatus->isEqualTo("warm-reset-complete")) {
        setProperty("Ath9kAR9002PLLStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kAR9002PLLStatus", "pci-state-ineligible");
        return;
    }

    const AR9002PLL::Bus bus = {
        this, powerRead32, powerWrite32, powerDelay, pllArmRestore, pllRestore32
    };
    AR9002PLL::Report report;
    const auto result = AR9002PLL::run(bus, report);
    setProperty("Ath9kAR9002PLLStatus", AR9002PLL::resultName(result));
    setProperty("Ath9kAR9002PLLStage", AR9002PLL::stageName(report.stage));
    setProperty("Ath9kAR9002PLLProgrammed", result == AR9002PLL::Result::Complete);
    setProperty("Ath9kAR9002PLLTouched", report.touched);
    setProperty("Ath9kAR9002PLLRestored", report.rollbackSucceeded);
    if (report.originalRead) {
        setProperty("Ath9kAR9002PLLInitialControl", static_cast<UInt64>(report.initialPLL), 32);
        setProperty("Ath9kAR9002PLLInitialClock", static_cast<UInt64>(report.initialClock), 32);
    }
    if (report.pllWritten)
        setProperty("Ath9kAR9002PLLReadback", static_cast<UInt64>(report.finalPLL), 32);
    if (report.derivedClockWritten)
        setProperty("Ath9kAR9002PLLDerivedClockReadback", static_cast<UInt64>(report.finalClock), 32);
    if (report.rollbackAttempted)
        setProperty("Ath9kAR9002PLLRollbackStatus",
                    report.rollbackSucceeded ? "restored" : "restore-failed");
    if (report.rollbackSucceeded)
        _pllRestoreArmed = false;
    IOLog("Ath9kMac: AR9287 PLL %s (stage=%s, touched=%s, rollback=%s)\n",
          AR9002PLL::resultName(result), AR9002PLL::stageName(report.stage),
          report.touched ? "yes" : "no",
          report.rollbackAttempted ? (report.rollbackSucceeded ? "restored" : "failed") : "none");
    inspectAR9002Reset(silicon);
    if (result == AR9002PLL::Result::Complete) {
        maybeRunIntegratedINI(silicon);
        inspectAR9287PHY(silicon);
    }
    else
        setProperty("Ath9kPHYStatus", "pll-not-verified");
}

void Ath9kPCIDevice::publishAR9287StageStatus()
{
    // Evidence is derived from actual completed hardware operations, never
    // from prepared EEPROM/plans or from the legacy INI rollback survey.
    using namespace Ath9k::AR9287OperationalStages;
    Evidence state;
    const OSString *eep = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *rtc = OSDynamicCast(OSString, getProperty("Ath9kAR9002PowerOnStatus"));
    const OSString *reset = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const UInt16 command = _pci ? _pci->configRead16(kIOPCIConfigCommand) : 0;
    state.ar9287 = Ath9k::ar9287Station(_chip);
    state.eepromValidated = eep && eep->isEqualTo("validated");
    state.pciMemoryEnabled = (command & 0x0002U) != 0;
    state.busMasterDisabled = (command & 0x0004U) == 0;
    state.txMuted = true; // No TX path registered in this version.
    state.recoveryUncertain = _recoveryUncertain ||
        _hardwareLifecycle.coldResetRequired();
    state.rtcVerified = rtc && rtc->isEqualTo("rtc-on-reset-pending") &&
        getProperty("Ath9kRXPoweredRegisterValuesValid") == kOSBooleanTrue;
    state.macResetVerified = state.rtcVerified && reset &&
        reset->isEqualTo("warm-reset-complete");
    state.pllVerified = state.macResetVerified && pll &&
        pll->isEqualTo("pll-registers-verified");
    // Intentionally leave all physical RF/calibration evidence false until
    // a *new* persistent operational sequence supplies and validates it.
    const Step blocker = next(state);
    const bool requested = getProperty("Ath9kExperimentalAR9287Stage1") == kOSBooleanTrue;
    setProperty("Ath9kAR9287NextRequiredStep", stepName(blocker));
    // The existing PLL test restores the previous clock value.  A passed
    // experiment proves individual access, not a persistent initialized PHY.
    setProperty("Ath9kAR9287Stage1DiagnosticComplete", stage1Complete(state));
    setProperty("Ath9kAR9287Stage1Complete", false);
    setProperty("Ath9kAR9287Stage2Complete", stage2Complete(state));
    setProperty("Ath9kAR9287Stage3Complete", stage3Complete(state));
    setProperty("Ath9kAR9287Stage1RTCVerified", state.rtcVerified);
    setProperty("Ath9kAR9287Stage1ResetVerified", state.macResetVerified);
    setProperty("Ath9kAR9287Stage1PLLVerified", state.pllVerified);
    const OSString *existing = OSDynamicCast(OSString, getProperty("Ath9kAR9287Stage1Status"));
    if (!existing || !existing->isEqualTo("conflicting-experiment-flags"))
        setProperty("Ath9kAR9287Stage1Status", !requested ? "not-requested" :
                    stage1Complete(state) ? "rtc-reset-pll-test-passed-not-operational" :
                    state.recoveryUncertain ? "recovery-uncertain-power-cycle" :
                    "stage1-incomplete-review-individual-status");
    setProperty("Ath9kAR9287PHYOperational", false);
}

void Ath9kPCIDevice::inspectAR9287PHY(const Ath9k::SiliconRevision &silicon)
{
    using namespace Ath9k;
    // This is a read-only diagnostic. The full INI data is staged separately,
    // but Linux process_ini also requires precise reset/analog/RF ordering
    // and board-specific overrides. Do not apply an isolated mode table.
    const OSNumber *tx = OSDynamicCast(OSNumber, getProperty("Ath9kEEPROMTXMask"));
    const OSNumber *rx = OSDynamicCast(OSNumber, getProperty("Ath9kEEPROMRXMask"));
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    if (!_pci || !Ath9k::ar9287Station(_chip) || !_bar0Map ||
        !eeprom || !eeprom->isEqualTo("validated") || tx==nullptr || rx==nullptr) {
        setProperty("Ath9kPHYStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kPHYStatus", "pci-state-ineligible");
        return;
    }

    const UInt32 txValue = tx->unsigned32BitValue();
    const UInt32 rxValue = rx->unsigned32BitValue();
    if (txValue > 0xffU || rxValue > 0xffU) {
        setProperty("Ath9kPHYStatus", "invalid-eeprom-chain-masks");
        return;
    }
    AR9287PHYPlan::Report report;
    const auto result = AR9287PHYPlan::inspect(
        _registers, silicon, pll && pll->isEqualTo("pll-registers-verified"),
        static_cast<uint8_t>(txValue), static_cast<uint8_t>(rxValue),
        static_cast<uint64_t>(_bar0Map->getLength()), report);

    setProperty("Ath9kPHYStatus", AR9287PHYPlan::resultName(result));
    setProperty("Ath9kPHYTXChainMask", static_cast<UInt64>(report.txMask), 8);
    setProperty("Ath9kPHYRXChainMask", static_cast<UInt64>(report.rxMask), 8);
    setProperty("Ath9kPHYProbeReadCount", static_cast<UInt64>(report.readCount), 8);
    setProperty("Ath9kPHYProbeMatchingHT20", static_cast<UInt64>(report.matchingHT20), 8);
    if (report.readCount) {
        setProperty("Ath9kPHYProbeFirstOffset", static_cast<UInt64>(AR9287PHYPlan::kProbeOffsets[0]), 32);
        setProperty("Ath9kPHYProbeFirstRaw", static_cast<UInt64>(report.probeValues[0]), 32);
    }
    if (report.readCount == AR9287PHYPlan::kProbeCount) {
        constexpr size_t last = AR9287PHYPlan::kProbeCount - 1;
        setProperty("Ath9kPHYProbeLastOffset", static_cast<UInt64>(AR9287PHYPlan::kProbeOffsets[last]), 32);
        setProperty("Ath9kPHYProbeLastRaw", static_cast<UInt64>(report.probeValues[last]), 32);
    }
    IOLog("Ath9kMac: AR9287 PHY INI HT20 read-only preflight %s (%u/%u probes, %u currently match plan)\n",
          AR9287PHYPlan::resultName(result), static_cast<unsigned>(report.readCount),
          static_cast<unsigned>(AR9287PHYPlan::kProbeCount),
          static_cast<unsigned>(report.matchingHT20));
    if (result == AR9287PHYPlan::Result::Inspected)
        inspectAR9287INITables(silicon, static_cast<uint8_t>(txValue),
                               static_cast<uint8_t>(rxValue));
    else
        setProperty("Ath9kINIStatus", "phy-preflight-not-complete");
}

void Ath9kPCIDevice::inspectAR9287INITables(const Ath9k::SiliconRevision &silicon,
                                            uint8_t txMask, uint8_t rxMask)
{
    using namespace Ath9k;
    if (!_bar0Map || !_pci) {
        setProperty("Ath9kINIStatus", "preconditions-failed");
        return;
    }
    const UInt16 pciCommand = _pci->configRead16(kIOPCIConfigCommand);
    if (!(pciCommand & 0x0002U) || (pciCommand & 0x0004U)) {
        setProperty("Ath9kINIStatus", "pci-state-ineligible");
        return;
    }
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    AR9287INIPlan::Report report;
    const auto result = AR9287INIPlan::inspect(
        _registers, silicon, pll && pll->isEqualTo("pll-registers-verified"),
        txMask, rxMask, static_cast<uint64_t>(_bar0Map->getLength()), report);

    setProperty("Ath9kINIStatus", AR9287INIPlan::resultName(result));
    setProperty("Ath9kINIProbeReadCount", static_cast<UInt64>(report.readCount), 8);
    setProperty("Ath9kINIProbeMatching", static_cast<UInt64>(report.matching), 8);
    if (report.readCount) {
        setProperty("Ath9kINIProbeFirstOffset",
                    static_cast<UInt64>(AR9287INIPlan::kProbes[0].offset), 32);
        setProperty("Ath9kINIProbeFirstRaw", static_cast<UInt64>(report.probeValues[0]), 64);
    }
    if (report.readCount == AR9287INIPlan::kProbeCount) {
        constexpr size_t last = AR9287INIPlan::kProbeCount - 1;
        setProperty("Ath9kINIProbeLastOffset",
                    static_cast<UInt64>(AR9287INIPlan::kProbes[last].offset), 32);
        setProperty("Ath9kINIProbeLastRaw", static_cast<UInt64>(report.probeValues[last]), 64);
    }
    IOLog("Ath9kMac: AR9287 complete 2G INI preflight %s (%u/%u samples, %u currently match)\n",
          AR9287INIPlan::resultName(result),
          static_cast<unsigned>(report.readCount),
          static_cast<unsigned>(AR9287INIPlan::kProbeCount),
          static_cast<unsigned>(report.matching));

    // Keep the dry-run validation independently of the separately gated
    // 0.0.22 hardware transaction below. It is not full RF initialization.
    const OSString *calibration = OSDynamicCast(OSString, getProperty("Ath9kCalibrationStatus"));
    const bool planPrerequisites = result == AR9287INIPlan::Result::Inspected &&
        calibration && calibration->isEqualTo("decoded-read-only");
    AR9287INIBulkPlan::Report bulk;
    const auto bulkResult = AR9287INIBulkPlan::prepare(
        silicon, txMask, rxMask, static_cast<uint64_t>(_bar0Map->getLength()),
        planPrerequisites, bulk);
    setProperty("Ath9kINIBulkPlanStatus", AR9287INIBulkPlan::resultName(bulkResult));
    setProperty("Ath9kINIBulkPlanRows", static_cast<UInt64>(bulk.rowCount), 16);
    setProperty("Ath9kINIBulkProcessINIRows", static_cast<UInt64>(bulk.processINIRows), 16);
    setProperty("Ath9kINIBulkCCKProfileRows", static_cast<UInt64>(bulk.cckProfileRows), 16);
    setProperty("Ath9kINIBulkModeRows", static_cast<UInt64>(AR9287INIBulkPlan::kModeCount), 16);
    setProperty("Ath9kINIBulkRXGainRows", static_cast<UInt64>(AR9287INIBulkPlan::kRXGainCount), 16);
    setProperty("Ath9kINIBulkTXGainRows", static_cast<UInt64>(AR9287INIBulkPlan::kTXGainCount), 16);
    setProperty("Ath9kINIBulkCommonRows", static_cast<UInt64>(AR9287INIBulkPlan::kCommonCount), 16);
    setProperty("Ath9kINIBulkSensitiveRows", static_cast<UInt64>(bulk.sensitiveRows), 16);
    setProperty("Ath9kINIBulkAnalogRows", static_cast<UInt64>(bulk.analogRows), 16);
    setProperty("Ath9kINIBulkMACControlRows", static_cast<UInt64>(bulk.macOrControlRows), 16);
    setProperty("Ath9kINIBulkPHYGainRows", static_cast<UInt64>(bulk.phyOrGainRows), 16);
    setProperty("Ath9kINIBulkIncrementalCandidates", static_cast<UInt64>(bulk.incrementalModeCandidates), 8);
    setProperty("Ath9kINIBulkFingerprint", static_cast<UInt64>(bulk.fingerprint), 32);
    IOLog("Ath9kMac: AR9287 bulk 2G/HT20 INI plan %s (%u digital/MAC/analog table entries, no writes)\n",
          AR9287INIBulkPlan::resultName(bulkResult),
          static_cast<unsigned>(bulk.rowCount));
    if (getProperty("Ath9kExperimentalPHY") == kOSBooleanTrue) {
        if (result == AR9287INIPlan::Result::Inspected)
            maybeTestPHYWrite(silicon, txMask, rxMask);
        else
            setProperty("Ath9kPHYWriteStatus", "ini-preflight-not-complete");
    }
    // Run the preview AFTER optional, immediately-restored PHY/ADDAC/INI
    // experiments: their real completion states are now visible.
    inspectAR9287Bringup(silicon, txMask, rxMask, bulk);
    if (fullBringupEnabled())
        maybeRunFullBringup(silicon, txMask, rxMask, bulk);
}

void Ath9kPCIDevice::inspectAR9287Bringup(const Ath9k::SiliconRevision &silicon,
                                           uint8_t txMask, uint8_t rxMask,
                                           const Ath9k::AR9287INIBulkPlan::Report &bulk)
{
    using namespace Ath9k;
    if (!_bar0Map || !_pci) {
        setProperty("Ath9kChannelPlanStatus", "bar0-not-available");
        return;
    }
    // Channel 1 / 2412 MHz / HT20 is the initial engineering profile;
    // regulatory authorization and transmit capability are separate work.
    constexpr uint8_t kEngineeringChannel = 1;
    const OSString *ini = OSDynamicCast(OSString, getProperty("Ath9kINIStatus"));
    const OSString *warm = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const bool prerequisites = ini && ini->isEqualTo("ini-tables-validated-read-only") &&
        warm && warm->isEqualTo("warm-reset-complete") &&
        pll && pll->isEqualTo("pll-registers-verified") &&
        (_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) == 0x0002U;

    AR9287ChannelPlan::Report channel;
    auto channelResult = AR9287ChannelPlan::prepare(
        silicon, txMask, rxMask, kEngineeringChannel,
        static_cast<uint64_t>(_bar0Map->getLength()), prerequisites, channel);
    if (channelResult == AR9287ChannelPlan::Result::PreparedReadOnly)
        channelResult = AR9287ChannelPlan::inspect(_registers, channel);
    setProperty("Ath9kChannelPlanStatus", AR9287ChannelPlan::resultName(channelResult));
    setProperty("Ath9kChannelPlanned", channelResult == AR9287ChannelPlan::Result::PreparedReadOnly);
    setProperty("Ath9kChannel", static_cast<UInt64>(channel.channel), 8);
    setProperty("Ath9kChannelFrequencyMHz", static_cast<UInt64>(channel.frequencyMHz), 16);
    setProperty("Ath9kChannelWidthMHz", static_cast<UInt64>(channel.widthMHz), 8);
    setProperty("Ath9kChannelCCKProfile", channel.japanCCK ? "japan-2484" : "normal");
    setProperty("Ath9kChannelSynthOffset", static_cast<UInt64>(AR9287ChannelPlan::kSynthControl), 32);
    setProperty("Ath9kChannelSynthSelectionPlanned", static_cast<UInt64>(channel.synthSelection), 32);
    setProperty("Ath9kChannelSynthPlannedLow30", static_cast<UInt64>(channel.synthProposedLow30), 32);
    setProperty("Ath9kChannelReadCount", static_cast<UInt64>(channel.readCount), 8);
    if (channel.readCount) {
        setProperty("Ath9kChannelSynthInitial", static_cast<UInt64>(channel.synthInitial), 32);
        setProperty("Ath9kChannelSynthPlannedPreserve", static_cast<UInt64>(channel.synthPreservingUpperBits), 32);
    }
    if (channel.readCount >= 2)
        setProperty("Ath9kChannelRXChainmaskInitial", static_cast<UInt64>(channel.rxChainmaskInitial), 32);
    if (channel.readCount >= 3)
        setProperty("Ath9kChannelPHYActiveInitial", static_cast<UInt64>(channel.phyActiveInitial), 32);

    // Snapshot the remaining two chain registers without touching RF or TX.
    // The initial RX value comes from the same read-only channel snapshot.
    uint32_t calChain = 0, selfgen = 0;
    const bool fullChainSnapshot = channel.readCount >= 3 &&
        _registers.read32(AR9287ChainmaskTest::kCALMask, calChain) &&
        _registers.read32(AR9287ChainmaskTest::kTXSelfgenMask, selfgen) &&
        calChain != 0xffffffffU && selfgen != 0xffffffffU;
    setProperty("Ath9kChainmaskPlanStatus",
                fullChainSnapshot ? "rx-cal-tx-mask-snapshot-read-only" :
                                    "chainmask-snapshot-unavailable");
    setProperty("Ath9kChainmaskEEPROMRX", static_cast<UInt64>(rxMask), 8);
    setProperty("Ath9kChainmaskEEPROMTX", static_cast<UInt64>(txMask), 8);
    if (fullChainSnapshot) {
        setProperty("Ath9kChainmaskRXInitial", static_cast<UInt64>(channel.rxChainmaskInitial), 32);
        setProperty("Ath9kChainmaskCALInitial", static_cast<UInt64>(calChain), 32);
        setProperty("Ath9kChainmaskTXSelfgenInitial", static_cast<UInt64>(selfgen), 32);
        setProperty("Ath9kChainmaskNeedsProgramming",
                    channel.rxChainmaskInitial != rxMask || calChain != rxMask ||
                    selfgen != txMask);
    }
    // Linux's channel set routine expects prior PHY/CCK initialization and
    // analog-bus selection. The 714-row INI plan does not satisfy those gates.
    setProperty("Ath9kSynthReadinessStatus",
                channelResult == AR9287ChannelPlan::Result::PreparedReadOnly ?
                "planned-not-safe-full-ini-and-cck-unprogrammed" :
                "blocked-channel-preflight");

    AR9287BringupPlan::Report pipeline;
    const AR9287BringupPlan::Visitor noWrites = {nullptr, nullptr};
    const bool phySelectRestored =
        getProperty("Ath9kPHYWriteRestored") == kOSBooleanTrue;
    const bool addacRestored =
        getProperty("Ath9kADDACRestored") == kOSBooleanTrue;
    const auto pipelineResult = AR9287BringupPlan::preview(
        channel, bulk, static_cast<uint64_t>(_bar0Map->getLength()),
        prerequisites, phySelectRestored, addacRestored, noWrites, pipeline);
    // AR9287 Linux-parity readiness is a conservative report: even 714
    // completed INI writes do not prove calibrated PHY or RX functionality.
    Ath9k::AR9287LinuxParity::Plan linuxPlan;
    linuxPlan.ar9287 = true;
    linuxPlan.frequencyMHz = channel.frequencyMHz;
    linuxPlan.widthMHz = channel.widthMHz;
    linuxPlan.rxMask = rxMask;
    linuxPlan.txMask = txMask;
    linuxPlan.iniValidated = pipelineResult == AR9287BringupPlan::Result::PlannedNoWrites;
    linuxPlan.eepromValidated = prerequisites;
    linuxPlan.ctlParsed = getProperty("Ath9kCalibrationStatus") != nullptr;
    // Linux parity values are prepared without writing new MMIO registers.
    // No TX power, RX-DMA or channel control is authorized by this plan.
    uint32_t diagValue = 0, pcuValue = 0, turboValue = 0;
    const bool linuxRegistersReadable =
        _registers.read32(Ath9k::AR9287LinuxRegisters::kDiagSW, diagValue) &&
        _registers.read32(Ath9k::AR9287LinuxRegisters::kPCUMiscMode2, pcuValue) &&
        _registers.read32(Ath9k::AR9287LinuxRegisters::kPHYTURBO, turboValue);
    const auto linuxRegs = linuxRegistersReadable ?
        Ath9k::Ath9kHAL::planAR9287HT20(diagValue, pcuValue, turboValue,
                                           true, channel.frequencyMHz == 2412) :
        Ath9k::AR9287LinuxRegisters::PlannedWrites();
    setProperty("Ath9kLinuxOverridesPlanned", static_cast<UInt64>(linuxRegs.count), 8);
    setProperty("Ath9kLinuxOverridesReadOnly", true);
    setProperty("Ath9kLinuxOverridesRegistersReadable", linuxRegistersReadable);
    setProperty("Ath9kLinuxParityStatus", Ath9k::AR9287LinuxParity::gateName(
                Ath9k::Ath9kHAL::rxReadiness(linuxPlan)));
    setProperty("Ath9kLinuxParityStages", static_cast<UInt64>(
                Ath9k::AR9287LinuxParity::kStepCount), 8);
    setProperty("Ath9kLinuxParityPreliminaryStages", static_cast<UInt64>(
                Ath9k::AR9287LinuxParity::implementedStages()), 8);
    setProperty("Ath9kPHYBringupPlanStatus", AR9287BringupPlan::resultName(pipelineResult));
    setProperty("Ath9kPHYBringupStages", static_cast<UInt64>(pipeline.stageCount), 8);
    setProperty("Ath9kPHYBringupPreflightStages", static_cast<UInt64>(pipeline.preflightStages), 8);
    setProperty("Ath9kPHYBringupPendingPreflights", static_cast<UInt64>(pipeline.pendingPreflightStages), 8);
    setProperty("Ath9kPHYBringupPlannedStages", static_cast<UInt64>(pipeline.plannedStages), 8);
    setProperty("Ath9kPHYBringupMissingStages", static_cast<UInt64>(pipeline.missingStages), 8);
    setProperty("Ath9kPHYBringupRowsWalked", static_cast<UInt64>(pipeline.walked), 16);
    setProperty("Ath9kPHYBringupMainRows", static_cast<UInt64>(pipeline.processINIRows), 16);
    setProperty("Ath9kPHYBringupCCKRows", static_cast<UInt64>(pipeline.cckRows), 8);
    setProperty("Ath9kPHYBringupSensitiveRows", static_cast<UInt64>(pipeline.sensitiveRows), 16);
    setProperty("Ath9kPHYBringupAnalogRows", static_cast<UInt64>(pipeline.analogRows), 16);
    setProperty("Ath9kPHYBringupFingerprint", static_cast<UInt64>(pipeline.fingerprint), 32);
    IOLog("Ath9kMac: AR9287 channel %u (%u MHz HT20) %s, full PHY/INI stage preview %s (%u INI rows, no writes)\n",
          static_cast<unsigned>(channel.channel), static_cast<unsigned>(channel.frequencyMHz),
          AR9287ChannelPlan::resultName(channelResult),
          AR9287BringupPlan::resultName(pipelineResult),
          static_cast<unsigned>(pipeline.walked));
}

