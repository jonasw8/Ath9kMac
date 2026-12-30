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
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/libkern.h>
#include <libkern/OSAtomic.h>

#define super IOService
OSDefineMetaClassAndStructors(Ath9kPCIDevice, IOService)

namespace {
// A family can match several boards. Only import the selected board's
// driver options. Never merge matching keys or a sibling's network profile.
const char *const ar9287Options[] = {
    "Ath9kAR9287SharedHAL", "Ath9kAR9287DiagnosticChannel", "Ath9kExperimentalAR9287PassiveRX",
    "Ath9kExperimentalAR9287ContinuousRX", "Ath9kExperimentalAR9287INI",
    "Ath9kExperimentalAR9287PHYAfterINI", "Ath9kExperimentalAR9287CalibrateAfterINI",
    "Ath9kExperimentalAR9287Stage1", "Ath9kExperimentalFullBringup",
    "Ath9kExperimentalINISurvey", "Ath9kExperimentalPHYProbe",
    "Ath9kExperimentalAR9287Station", "Ath9kStationSSID", "Ath9kStationBSSID",
    "Ath9kStationCountry", "Ath9kStationHT20", "Ath9kStationTXAMSDU",
    "Ath9kStationPowerSave", "Ath9kUAPSD", "Ath9kStationWPA2", "Ath9kStationPSK",
    "Ath9kStationPowerLimitTwiceDb", "Ath9kStationRTSThreshold",
    "Ath9kAR9287HardwareCCMPRX", "Ath9kAR9287LargeRX", "Ath9kLegacyRateControl", "Ath9kTXBatchLimit", "Ath9kAR9287ExperimentalTXChaining",
    "Ath9kTXCompletionPollMs", "Ath9kNativeRXImmediate", "Ath9kNativeRX", "Ath9kRepairRXStats",
    "Ath9kRuntimeControl", "Ath9kExperimentalPowerOn", "Ath9kExperimentalWarmReset",
    "Ath9kExperimentalPLL", "Ath9kExperimentalPHY", "Ath9kExperimentalADDAC",
    "Ath9kExperimentalINIMode", "Ath9kExperimentalINIExtended",
    "Ath9kExperimentalINIDigital", "Ath9kExperimentalChainmask"
};
const char *const ar9485Options[] = {
    "Ath9kAR9485TXAggregateDepth", "Ath9kAR9485HardwareCCMPTX",
    "Ath9kAR9485ForcePolling", "Ath9kAR9485AllowMSI", "Ath9kAR9485ExperimentalFastScan",
    "Ath9kAR9485HardwareCCMPRX", "Ath9kNativeRX", "Ath9kNativeRXImmediate", "Ath9kRepairRXStats"
};
const char *const ar9565Options[] = {
    "Ath9kAR9565DisableMSI", "Ath9kAR9565HardwareCCMPTX", "Ath9kAR9565HardwareCCMPRX",
    "Ath9kNativeRX", "Ath9kNativeRXImmediate", "Ath9kRepairRXStats"
};

template <size_t N>
bool applyOptions(IOService &service, const char *model, const char *const (&keys)[N])
{
    auto *raw = service.getProperty(model);
    if (!raw) return true;
    auto *options = OSDynamicCast(OSDictionary, raw);
    if (!options) return false;
    for (const char *key : keys) {
        auto *value = options->getObject(key);
        if (value && !service.setProperty(key, value)) return false;
    }
    return true;
}

bool selectOptions(IOService &service, const Ath9k::ChipProfile &chip)
{
    bool ok = true;
    if (Ath9k::ar9287Station(&chip))
        ok = applyOptions(service, chip.pcie ? "AR9287" : "AR9287PCI", ar9287Options);
    else if (chip.deviceID == 0x0032 || chip.deviceID == 0x0037)
        ok = applyOptions(service, "AR9485", ar9485Options);
    else if (chip.deviceID == 0x0036)
        ok = applyOptions(service, "AR9565", ar9565Options);
    // Drop the source dictionaries before publishing any service, including
    // the unused PCI/PCIe profile which may contain a legacy station PSK.
    service.removeProperty("AR9287");
    service.removeProperty("AR9287PCI");
    service.removeProperty("AR9485");
    service.removeProperty("AR9565");
    return ok;
}
} // namespace

IOService *Ath9kPCIDevice::probe(IOService *provider, SInt32 *score)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci)
        return nullptr;

    const UInt16 vendor = pci->configRead16(kIOPCIConfigVendorID);
    const UInt16 device = pci->configRead16(kIOPCIConfigDeviceID);
    const auto *chip = Ath9k::findChip(vendor, device);
    if (!chip)
        return nullptr;

    // IOPCIMatch can also match the subsystem. Check the primary chip.
    if (auto *raw = getProperty("Ath9kMatchFamily")) {
        const auto *family = OSDynamicCast(OSString, raw);
        if (!family || !family->isEqualTo(Ath9k::familyName(chip->family))) return nullptr;
    }
    if (getProperty("Ath9kEnableReadOnlyProbe") == kOSBooleanTrue)
        return probeReadOnly(provider, score);

    // Preserve the original AR9287 priority without raising the other AR9002 IDs.
    if (score && Ath9k::ar9287Station(chip)) *score = 1000;
    return super::probe(provider, score);
}

void Ath9kPCIDevice::free()
{
    if (_readOnlyCandidate) {
        _readOnlyCandidate->release();
        _readOnlyCandidate = nullptr;
    }
    super::free();
}

bool Ath9kPCIDevice::start(IOService *provider)
{
    if (getProperty("Ath9kEnableReadOnlyProbe") == kOSBooleanTrue) return false;
    if (!super::start(provider))
        return false;

    _pci = OSDynamicCast(IOPCIDevice, provider);
    if (!_pci) {
        IOLog("Ath9kMac: provider is not a PCI device\n");
        super::stop(provider);
        return false;
    }
    const char *const startupKeys[]={"Ath9kBAR0Status","Ath9kSREVRaw","Ath9kEEPROMStatus",
        "Ath9kPassiveRXBlocker","Ath9kFamilyHALAttachResult","Ath9kFamilyHALAttachErrno",
        "Ath9kFamilyLastFailedRegister","Ath9kFamilyPCISubsystem","Ath9kFamilyCalibrationStorage"};
    auto startupFailure=[this,&startupKeys](const char *stage){
        // The child service may disappear when start() fails. Only copy
        // bounded PCI/radio diagnostics to the surviving provider.
        _pci->setProperty("Ath9kStartResult","failed");
        _pci->setProperty("Ath9kStartFailure",stage);
        _pci->setProperty("Ath9kStartDriverVersion",Ath9k::kDriverVersion);
        for(const auto *key:startupKeys){
            if(auto *value=getProperty(key))_pci->setProperty(key,value);
        }
    };
    auto startupComplete=[this]{
        _pci->removeProperty("Ath9kStartFailure");
        _pci->setProperty("Ath9kStartResult","started");
        _pci->setProperty("Ath9kStartDriverVersion",Ath9k::kDriverVersion);
    };
    if (!_pci->open(this)) {
        startupFailure("pci-open");
        IOLog("Ath9kMac: cannot open PCI device\n");
        _pci = nullptr;
        super::stop(provider);
        return false;
    }
    _providerOpened = true;
    const UInt16 vendor = _pci->configRead16(kIOPCIConfigVendorID);
    const UInt16 device = _pci->configRead16(kIOPCIConfigDeviceID);
    const UInt8 revision = _pci->configRead8(kIOPCIConfigRevisionID);
    char identity[24];
    snprintf(identity,sizeof(identity),"%04x:%04x rev %02x",unsigned(vendor),unsigned(device),unsigned(revision));
    _pci->setProperty("Ath9kStartPCIIdentity",identity);
    _pci->removeProperty("Ath9kStartFailure");
    for(const auto *key:startupKeys)_pci->removeProperty(key);
    if (!_hardwareLifecycle.attach()) {
        startupFailure("pci-lifecycle");
        _recoveryUncertain = true;
        releasePCI();
        super::stop(provider);
        return false;
    }

    _chip = Ath9k::findChip(vendor,device);
    if (!_chip) {
        startupFailure("unsupported-pci-identity");
        IOLog("Ath9kMac: unsupported PCI identity\n");
        releasePCI();
        super::stop(provider);
        return false;
    }

    if (!selectOptions(*this, *_chip)) {
        startupFailure("model-options");
        releasePCI();
        super::stop(provider);
        return false;
    }
    const Ath9k::FamilyOps &ops = Ath9k::familyOps(_chip->family);
    setProperty("Ath9kChipset", _chip->name);
    setProperty("Ath9kPCIExpress", _chip->pcie);
    setProperty("Ath9kFamily", ops.name);
    setProperty("Ath9kEEPROMLayout", Ath9k::eepromLayoutName(_chip->eepromLayout));
    setProperty("Ath9kPCIRevision", static_cast<UInt64>(revision), 8);
    setProperty("Ath9kHardwareInitialized", false);
    // Choose once before either backend touches the BAR. The original static
    // station and bench path owns its private EEPROM/PHY only when selected.
    const bool useShared9287=Ath9k::ar9287Station(_chip)&&
        getProperty("Ath9kAR9287SharedHAL")==kOSBooleanTrue&&
        getProperty("Ath9kExperimentalAR9287Station")!=kOSBooleanTrue&&
        getProperty("Ath9kRuntimeControl")!=kOSBooleanFalse;
    if(Ath9k::ar9287Station(_chip))setProperty("Ath9kAR9287SharedHALActive",useShared9287);
    if(useShared9287){
        removeProperty("Ath9kStationPSK");
        removeProperty("Ath9kStationSSID");
        removeProperty("Ath9kStationBSSID");
        setProperty("Ath9kFamilyLargeRX",getProperty("Ath9kAR9287LargeRX")!=kOSBooleanFalse);
        setProperty("Ath9kFamilyHardwareCCMPRX",getProperty("Ath9kAR9287HardwareCCMPRX")==kOSBooleanTrue);
    }
    if(!Ath9k::ar9287Station(_chip)||useShared9287){
        setProperty("Ath9kDriverVersion",Ath9k::kDriverVersion);
        setProperty("Ath9kDriverBuild",static_cast<UInt64>(Ath9k::kDriverBuild),32);
        setProperty("Ath9kRadioBackend","linux-hardware-station");
        if(startFamilyStation()){startupComplete();return true;}
        const auto *stage=OSDynamicCast(OSString,getProperty("Ath9kFamilyStartStage"));
        startupFailure(stage?stage->getCStringNoCopy():"family-start");
        _serviceStopping=true;
        stopFamilyStation();
        releasePCI();
        super::stop(provider);
        return false;
    }
    setProperty("Ath9kRecoveryState", "power-on-not-run");
    setProperty("Ath9kHardwarePhase", Ath9k::phaseName(_hardwareLifecycle.phase()));
    setProperty("Ath9kRXOperational", false);
    setProperty("Ath9kDMABusMasterEnabled", false);
    setProperty("Ath9kPHYOperational", false);
    setProperty("Ath9kLegacyRXDMAImplemented", true);
    setProperty("Ath9kLegacyRXStatusDecoderImplemented", true);
    setProperty("Ath9kLegacyRXBeaconDecodeImplemented", true);
    setProperty("Ath9kLegacyRXDMAHardwareMapped", false);
    setProperty("Ath9kLegacyRXHardwarePathStatus", "bounded-passive-rx-opt-in");
    setProperty("Ath9kHardwareRecoveryPolicy", "opaque-mmio-never-replayed");
    setProperty("Ath9kPassiveRXDMABlocked", true);
    setProperty("Ath9kPassiveRXHardwareReady", false);
    setProperty("Ath9kPassiveRXBlocker", "not-inspected");
    setProperty("Ath9kAGCCalibrationStatus", "not-inspected");
    setProperty("Ath9kAGCCalibrationApplied", false);
    setProperty("Ath9kAR9287Stage1Requested",
                getProperty("Ath9kExperimentalAR9287Stage1") == kOSBooleanTrue);
    setProperty("Ath9kAR9287Stage1Status", "not-requested");
    setProperty("Ath9kIntegratedINIStatus", "disabled");
    setProperty("Ath9kIntegratedINIStage", "not-started");
    setProperty("Ath9kIntegratedINIRows", static_cast<UInt64>(0), 16);
    setProperty("Ath9kIntegratedINIHardwareCalibrated", false);
    setProperty("Ath9kIntegratedINIPowerCycleRequired", false);
    setProperty("Ath9kIntegratedINIPHYProbeRequested",
                getProperty("Ath9kExperimentalAR9287PHYAfterINI") == kOSBooleanTrue);
    setProperty("Ath9kIntegratedINIPHYOffConfirmed", false);
    setProperty("Ath9kIntegratedINIInitialPHYOffConfirmed", false);
    setProperty("Ath9kIntegratedINIPHYActiveConfirmed", false);
    setProperty("Ath9kIntegratedINIFailureValid", false);
    setProperty("Ath9kIntegratedINICalibrationStage", "not-requested");
    setProperty("Ath9kIntegratedINICalibrationResult", "not-requested");
    setProperty("Ath9kIntegratedININFStarted", false);
    setProperty("Ath9kIntegratedINIIQComplete", false);
    setProperty("Ath9kIntegratedININFLoaded", false);
    setProperty("Ath9kIntegratedINIIQPending", false);
    setProperty("Ath9kIntegratedINIIQTimerSchedulingFailed", false);
    setProperty("Ath9kIntegratedINIIQElapsedMs", static_cast<UInt64>(0), 32);
    setProperty("Ath9kIntegratedINIIQLastRaw", static_cast<UInt64>(0), 32);
    setProperty("Ath9kIntegratedINICalibrationRequested",
                getProperty("Ath9kExperimentalAR9287CalibrateAfterINI") == kOSBooleanTrue);
    setProperty("Ath9kAR9287Stage2Status", "digital-and-analog-executors-host-only");
    setProperty("Ath9kAR9287Stage3Status", "agc-nf-start-iq-executor-optional-pa-nf-verify-pending");
    setProperty("Ath9kAR9287Stage2DigitalExecutorPorted", true);
    setProperty("Ath9kAR9287Stage2AnalogExecutorPorted", true);
    setProperty("Ath9kAR9287Stage3AGCExecutorPorted", true);
    setProperty("Ath9kAR9287PHYOperational", false);
    setProperty("Ath9kAR9287TXMuted", true);

    setProperty("Ath9kDriverVersion",Ath9k::kDriverVersion);
    setProperty("Ath9kDriverBuild",static_cast<UInt64>(Ath9k::kDriverBuild),32);
    IOLog("Ath9kMac: v%s attached %s (%04x:%04x), PCI revision %02x, family %s\n",
          Ath9k::kDriverVersion,_chip->name, vendor, device, revision, ops.name);
    { // Network frontend and radio share the same serialized workloop.
        _iqWorkLoop = IOWorkLoop::workLoop();
        if (_iqWorkLoop) {
            _iqTimer = IOTimerEventSource::timerEventSource(this, &Ath9kPCIDevice::iqTimerCallback);
            if (_iqTimer && _iqWorkLoop->addEventSource(_iqTimer) != kIOReturnSuccess) {
                _iqTimer->release();
                _iqTimer = nullptr;
            }
        }
        setProperty("Ath9kIntegratedINIIQTimerAvailable", _iqTimer != nullptr);
        if (!_iqTimer) { startupFailure("ar9287-radio-timer"); stop(provider); return false; }
    }
    setProperty("Ath9kPassiveRXStatus", "disabled");
    if(!initializeControl()){startupFailure("ar9287-control");stop(provider);return false;}
    inspectBAR0();
    if(!_powerMap||!_passiveRX){startupFailure("ar9287-bar-eeprom-dma-irq");stop(provider);return false;}
    if(!initializeDevicePower()){startupFailure("ar9287-power");stop(provider);return false;}
    // Physical RX requires calibrated RF, a verified 32-bit DMA mapping and
    // IRQ/stop handling. Host-side descriptor parsing does not satisfy them.
    Ath9k::AR9002PassiveRXGate::Conditions rx;
    const OSString *ee = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    rx.eepromValidated = ee && ee->isEqualTo("validated");
    if (!getProperty("Ath9kPassiveRXBlocker"))
        setProperty("Ath9kPassiveRXBlocker", Ath9k::AR9002PassiveRXGate::name(
            Ath9k::AR9002PassiveRXGate::evaluate(rx)));
    IOLog("Ath9kMac: %s: AR9287 runtime with gated station TX/RX and Ethernet frontend\n",Ath9k::kDriverVersion);
    if(!createNetworkInterface()){startupFailure("ar9287-ethernet");stop(provider);return false;}
    startupComplete();
    registerService();
    return true;
}

void Ath9kPCIDevice::unmapBAR0()
{
    _registers.detach();
    if (_bar0Map) {
        _bar0Map->release();
        _bar0Map = nullptr;
    }
}

void Ath9kPCIDevice::releasePCI()
{
    // Undo the experimental RTC power transition while PCI memory is mapped,
    // before the established read-only BAR mapping and PCI decode are removed.
    releasePowerOn();
    if (!_hardwareLifecycle.stop()) {
        setProperty("Ath9kHardwarePhase", "recovery-uncertain");
        IOLog("Ath9kMac: hardware phase remains recovery-uncertain after PCI detach\n");
    } else {
        setProperty("Ath9kHardwarePhase", Ath9k::phaseName(_hardwareLifecycle.phase()));
    }
    unmapBAR0();
    if (_restorePCIMemory && _providerOpened && _pci) {
        // Restore only after MMIO is fully unmapped; leave all other PCI
        // Command bits untouched (in particular Bus Master Enable).
        _pci->setMemoryEnable(_previousPCIMemoryEnable);
        IOLog("Ath9kMac: restored previous PCI memory decode state (%s)\n",
              _previousPCIMemoryEnable ? "enabled" : "disabled");
    }
    _restorePCIMemory = false;
    _previousPCIMemoryEnable = false;
    if (_providerOpened && _pci)
        _pci->close(this);
    _providerOpened = false;
    _pci = nullptr;
    _chip = nullptr;
}

void Ath9kPCIDevice::stop(IOService *provider)
{
    IOLog("Ath9kMac: stopping PCI service\n");
    _serviceStopping=true;
    if(_familyStation){
        stopFamilyStation();
        releasePCI();
        super::stop(provider);
        return;
    }
    stopDevicePower();
    stopControl();
    releaseNetworkInterface();
    stopIntegratedIQ();
    releaseControl();
    releasePCI();
    super::stop(provider);
}
