// Explicitly opt-in, one-shot AR9287 INI / RF / PHY diagnostic runtime.
// No automatic attempts or journal replay. RX DMA has a separate opt-in owner.
#include "Ath9kPCIDevice.hpp"
#include "Ath9kPassiveRXResources.hpp"
#include "Ath9kControlState.hpp"
#include "Ath9kKernelMMIO.hpp"
#include "../Hardware/Families/AR9002/AR9287IntegratedINI.hpp"
#include "../Hardware/Families/AR9002/AR9287BoardValues.hpp"
#include "../Hardware/Families/AR9002/AR9287AnalogPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287ChannelPlan.hpp"
#include "../Hardware/Families/AR9002/AR9002PHYCalibrator.hpp"
#include "../Hardware/RX/AR9002PassiveRXGate.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IONotifier.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSNumber.h>
#include <kern/clock.h>

namespace {
struct INIPreparationWorkspace final:Ath9k::AR9287IntegratedINI::Workspace {
    static void *operator new(size_t bytes) noexcept{return IOMalloc(bytes);}
    static void operator delete(void *p) noexcept{if(p)IOFree(p,sizeof(INIPreparationWorkspace));}
};
}

bool Ath9kPCIDevice::integratedRead32(void *owner, uint32_t offset, uint32_t *value)
{
    Ath9kPCIDevice *dev = static_cast<Ath9kPCIDevice *>(owner);
    if (!dev || !dev->_devicePowerOn || !dev->_integratedRunning || !dev->_pci || !dev->_powerMap ||
        (dev->_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U)
        return false;
    return Ath9k::Ath9kKernelMMIO::read32(dev->_powerMap, offset, value);
}

bool Ath9kPCIDevice::integratedWrite32(void *owner, uint32_t offset, uint32_t value)
{
    using namespace Ath9k;
    Ath9kPCIDevice *dev = static_cast<Ath9kPCIDevice *>(owner);
    if (!dev || !dev->_devicePowerOn || !dev->_integratedRunning || !dev->_pci || !dev->_powerMap ||
        dev->_recoveryUncertain ||
        dev->getProperty("Ath9kExperimentalAR9287INI") != kOSBooleanTrue ||
        (dev->_pci->configRead16(kIOPCIConfigCommand) & 0x0006U) != 0x0002U ||
        !ReadOnlyMMIO::valid32(dev->_powerMap->getLength(), offset))
        return false;

    bool allowed = false;
    for (size_t i = 0; i < AR9287INIBulkPlan::kTotalCount && !allowed; ++i) {
        const bool wide=dev->_passiveRX&&dev->_passiveRX->stationRequested&&dev->_passiveRX->station.config.secondary;
        const auto row = AR9287INIBulkPlan::at(i,wide);
        allowed = row.offset == offset && row.value == value;
    }
    const uint32_t special[] = {
        AR9002Reset::kRTCPLLControl, AR9002PLL::kRTCSleepClock,
        AR9287FullBringup::kPHYSelect, AR9287FullBringup::kADCSerial,
        AR9287LinuxRegisters::kDiagSW, AR9287LinuxRegisters::kPCUMiscMode2,
        AR9287LinuxRegisters::kPHYTURBO, AR9287LinuxRegisters::k2040Mode,
        AR9287LinuxRegisters::kGTXTO, AR9287LinuxRegisters::kCST,
        AR9287LinuxRegisters::kPHYMode, AR9287OLCPlan::kPowerControl9,
        AR9287ChannelPlan::kSynthControl, AR9002CalibrationPlan::kAGCControl
    };
    for (size_t i = 0; i < sizeof(special)/sizeof(special[0]); ++i)
        if (offset == special[i]) allowed = true;
    for (size_t i = 0; i < AR9287ChainmaskTest::kRegisterCount; ++i)
        if (offset==AR9287ChainmaskTest::kOffsets[i]&&dev->_boardCalibrationValid&&
            (value==1U||value==3U)&&value==(i==2?dev->_boardCalibration.txMask:dev->_boardCalibration.rxMask))
            allowed = true;
    if (dev->_boardCalibrationValid) {
        if (AR9287RFSetup::writable(offset) ||
            AR9287PowerControl::writable(offset,!dev->_boardCalibration.openLoop)) allowed = true;
        // Board register offsets are fixed for this AR9287 profile. Values
        // are derived and checked once by run(), not rebuilt on each MMIO.
        const uint32_t boardOffsets[] = {0x9964,0x9960,0xa960,0x9920,0xa920,
            0xa20c,0xb20c,0x9848,0xa848,0x9844,0x9850,0x9834,0x9828,0x9864,
            0x99b8,0x9824,0x7808,0x785c,0x78b4,0x7898};
        for (uint32_t r : boardOffsets) if (r==offset) allowed=true;
    }
    // Scoped allow-list for AR9287 HT20 calibration, enabled ONLY while
    // the explicitly authorized bounded PHY-calibration experiment runs.
    if (dev->_integratedCalAuthorized) {
        const uint32_t calibrationOffsets[] = {
            AR9002PHYCalibrator::kCalMode, AR9002PHYCalibrator::kTiming4,
            AR9002NoiseFloor::kCCA0, AR9002NoiseFloor::kCCA1,0x99bc,0xa9bc,
            AR9002PHYCalibrator::kTiming4 + AR9002PHYCalibrator::kTiming4ChainStride
        };
        for (size_t i = 0; i < sizeof(calibrationOffsets)/sizeof(calibrationOffsets[0]); ++i)
            if (offset == calibrationOffsets[i]) allowed = true;
    }
    if (offset == AR9287ChannelPlan::kPHYActive)
        allowed = value == 0U || (value == 1U && dev->_integratedPHYAuthorized);
    if (!allowed) return false;
    return Ath9kKernelMMIO::write32(dev->_powerMap, offset, value);
}

uint64_t Ath9kPCIDevice::integratedNowMs(void *)
{
    uint64_t absolute = 0, ns = 0;
    clock_get_uptime(&absolute);
    absolutetime_to_nanoseconds(absolute, &ns);
    return ns / 1000000ULL;
}

void Ath9kPCIDevice::maybeRunIntegratedINI(const Ath9k::SiliconRevision &silicon)
{
    if (getProperty("Ath9kExperimentalAR9287INI") != kOSBooleanTrue) return;
    if (!_iqWorkLoop) {
        setProperty("Ath9kIntegratedINIStatus", "serialized-workloop-unavailable");
        return;
    }
    // DMA preparation may sleep: keep it outside runAction/workloop gate.
    (void)preparePassiveRX();
    if(_control&&!_control->legacy){
        if(passiveRXPrepared()&&!prepareStationTXMemory())controlFailure("tx-resource-preparation-failed");
        return; // App mode is dormant until an authorized scan/connect request.
    }
    // Synchronous gated entry: the timer cannot race initial publication.
    Ath9k::SiliconRevision copy = silicon;
    (void)_iqWorkLoop->runAction(&Ath9kPCIDevice::beginIntegratedINIAction, this, &copy);
}

IOReturn Ath9kPCIDevice::beginIntegratedINIAction(OSObject *owner, void *arg,
                                                void *, void *, void *)
{
    if (!owner || !arg) return kIOReturnBadArgument;
    auto *dev = static_cast<Ath9kPCIDevice *>(owner);
    if(dev->passiveRXPrepared()&&!dev->configurePCIePower(false)){
        dev->setProperty("Ath9kIntegratedINIStatus","pcie-power-setup-failed");return kIOReturnError;}
    dev->runIntegratedINI(*static_cast<const Ath9k::SiliconRevision *>(arg));
    return kIOReturnSuccess;
}

void Ath9kPCIDevice::runIntegratedINI(const Ath9k::SiliconRevision &silicon)
{
    using namespace Ath9k;
    if (getProperty("Ath9kExperimentalAR9287INI") != kOSBooleanTrue) return;
    if (_integratedAttempted || _integratedRunning || _integratedAsyncPending) return;
    if (_passivePowerBlocked) {
        setProperty("Ath9kIntegratedINIStatus","system-power-transition-blocked");return;
    }
    setProperty("Ath9kIntegratedINIStatus", "checking-prerequisites");
    const OSString *eeprom = OSDynamicCast(OSString, getProperty("Ath9kEEPROMStatus"));
    const OSString *reset = OSDynamicCast(OSString, getProperty("Ath9kAR9002WarmResetStatus"));
    const OSString *pll = OSDynamicCast(OSString, getProperty("Ath9kAR9002PLLStatus"));
    const UInt16 command=_pci?_pci->configRead16(kIOPCIConfigCommand):0xffffU;
    // Snapshot every gate so a failure is diagnosable without another build.
    // These are evidence checks, not permissions derived from writable text.
    uint32_t missing=0;
    if (!_pci || command==0xffffU) missing|=0x001U;
    if (!_powerMap) missing|=0x002U;
    if (!_boardCalibrationValid) missing|=0x004U;
    if (_recoveryUncertain) missing|=0x008U;
    if (!Ath9k::ar9287Station(_chip) || !isAR9287(silicon)) missing|=0x010U;
    if (!eeprom || !eeprom->isEqualTo("validated")) missing|=0x020U;
    if (!reset || !reset->isEqualTo("warm-reset-complete")) missing|=0x040U;
    if (!pll || !pll->isEqualTo("pll-registers-verified")) missing|=0x080U;
    if (!(command&2U)) missing|=0x100U;
    if (command&4U) missing|=0x200U;
    if (getProperty("Ath9kExperimentalAR9287Stage1")==kOSBooleanTrue) missing|=0x400U;
    if (fullBringupEnabled()) missing|=0x800U;
    static const char *const reasons[]={"pci-unavailable","writable-bar-unavailable",
        "board-calibration-invalid","recovery-uncertain","silicon-not-ar9287",
        "eeprom-not-validated","warm-reset-not-verified","pll-not-verified",
        "pci-memory-disabled","pci-bus-master-enabled","stage1-conflict","full-bringup-conflict"};
    const char *blocker="ready";
    for (unsigned i=0;i<sizeof(reasons)/sizeof(reasons[0]);++i)
        if (missing&(1U<<i)) {blocker=reasons[i];break;}
    setProperty("Ath9kIntegratedINIPrerequisiteMask",static_cast<UInt64>(missing),32);
    setProperty("Ath9kIntegratedINIPrerequisiteBlocker",blocker);
    setProperty("Ath9kIntegratedINIPCICommandAtEntry",static_cast<UInt64>(command),16);
    setProperty("Ath9kIntegratedINIBoardCalibrationValid",_boardCalibrationValid);
    setProperty("Ath9kDMABusMasterEnabled",command!=0xffffU && (command&4U)!=0);
    setProperty("Ath9kPCIBusMasterEnabled",command!=0xffffU && (command&4U)!=0);
    if (missing) {
        setProperty("Ath9kIntegratedINIStatus", "prerequisites-not-met");
        IOLog("Ath9kMac: integrated INI blocked: %s mask=%03x PCI Command=%04x\n",
            blocker,missing,command);
        return;
    }
    const bool phyProbe =
        getProperty("Ath9kExperimentalAR9287PHYAfterINI") == kOSBooleanTrue;
    const bool deepCal =
        getProperty("Ath9kExperimentalAR9287CalibrateAfterINI") == kOSBooleanTrue;
    if (deepCal && !_iqTimer) {
        setProperty("Ath9kIntegratedINIStatus", "iq-timer-unavailable");
        return;
    }
    if (deepCal && !phyProbe) {
        setProperty("Ath9kIntegratedINIStatus", "calibration-requires-phy-probe");
        return;
    }
    AR9287IntegratedINI::Preconditions pre;
    pre.ar9287Revision11 = silicon.macRevision >= 1;
    pre.macRevision = silicon.macRevision;
    setProperty("Ath9kIntegratedINIMACRevision", static_cast<UInt64>(pre.macRevision), 8);
    const OSNumber *channel = OSDynamicCast(OSNumber, getProperty("Ath9kAR9287DiagnosticChannel"));
    const uint32_t channelNumber = channel!=nullptr? channel->unsigned32BitValue() : 1;
    if (channelNumber < 1 || channelNumber > 13) {
        setProperty("Ath9kIntegratedINIStatus", "unsupported-diagnostic-channel");
        return;
    }
    pre.frequencyMHz = AR9287ChannelPlan::frequencyMHz(static_cast<uint8_t>(channelNumber));
    pre.secondary=_passiveRX&&_passiveRX->stationRequested?_passiveRX->station.config.secondary:0;
    const auto *selectedCountry=OSDynamicCast(OSString,getProperty("Ath9kStationCountry"));
    const char *alpha2=(_control&&_control->owned)?_control->country:
        selectedCountry?selectedCountry->getCStringNoCopy():"00";
    const auto decision=Regulatory::decide(_boardCalibration.regulatoryDomain[0],alpha2,ChannelSpec{uint8_t(channelNumber),pre.secondary},20);
    pre.regulatoryRXAllowed=decision.result==Regulatory::Result::Ready||decision.result==Regulatory::Result::PassiveOnly;
    pre.passiveCTL=decision.cfgCTL;
    setProperty("Ath9kIntegratedINIPassiveCTL",static_cast<UInt64>(pre.passiveCTL),8);
    setProperty("Ath9kIntegratedINIRegulatoryRXAllowed",pre.regulatoryRXAllowed);
    setProperty("Ath9kIntegratedINIRequestedChannel",static_cast<UInt64>(channelNumber),8);
    pre.resetGeneration = _resetGeneration;
    pre.eepromValidated = true;
    pre.rtcOn = true;  // physical RTC state is independently re-read by run()
    pre.resetVerified = true;
    pre.pllDiagnosticVerified = true;
    pre.pciMemoryOnly = true;
    pre.rxAndTxMuted = true; // BME off, RX PCU guarded during RF preparation
    pre.retainPHYForRX = phyProbe && deepCal && passiveRXPrepared() &&
        getProperty("Ath9kExperimentalAR9287PassiveRX") == kOSBooleanTrue;
    pre.authorizedINI = true;
    pre.authorizedPHYProbe = phyProbe;
    pre.authorizedDeepCalibration = deepCal;
    pre.txMask = _boardCalibration.txMask;
    pre.rxMask = _boardCalibration.rxMask;
    pre.barLength = _powerMap->getLength();
    const AR9287IntegratedINI::Bus bus = {
        this, integratedRead32, integratedWrite32, powerDelay, integratedNowMs
    };
    auto *workspace=new INIPreparationWorkspace;
    if(!workspace){setProperty("Ath9kIntegratedINIStatus","workspace-allocation-failed");return;}
    _integratedPHYAuthorized = phyProbe;
    _integratedCalAuthorized = deepCal;
    _integratedRunning = true;
    AR9287IntegratedINI::Report report;
    HardwareContext context{_chip,0,{this,integratedRead32,integratedWrite32}};
    auto result = Ath9kHAL::prepareAR9287(ar9002Ops(),context,bus,pre,_boardCalibration,report,*workspace);
    delete workspace;
    _integratedAttempted = report.anyWrite;
    if (result == AR9287IntegratedINI::Result::PHYCalibrationPending) {
        _iqIntegratedReport = report;
        _integratedAsyncPending = true;
        if (_iqTimer->setTimeoutMS(AR9002PHYCalibrator::kAsyncIQTickMs) != kIOReturnSuccess) {
            setProperty("Ath9kIntegratedINIIQTimerSchedulingFailed", true);
            (void)AR9287IntegratedINI::cancelCalibration(bus, _iqIntegratedReport);
            _integratedAsyncPending = false;
            report = _iqIntegratedReport;
        } else {
            setProperty("Ath9kIntegratedINIIQPending", true);
            publishIntegratedINIReport(report);
            return; // Keep PHY and MMIO ownership until timer completion.
        }
    }
    _integratedRunning = false;
    _integratedPHYAuthorized = false;
    _integratedCalAuthorized = false;
    _iqIntegratedReport=report; // Keep non-pending failures, never the previous channel's report.
    publishIntegratedINIReport(_iqIntegratedReport);
}

void Ath9kPCIDevice::publishIntegratedINIReport(const Ath9k::AR9287IntegratedINI::Report &report)
{
    using namespace Ath9k;
    const auto result = report.result;
    setProperty("Ath9kIntegratedINIReportScope","phy-preparation-and-calibration");
    setProperty("Ath9kIntegratedINIPowerPlanStatus",AR9287PowerControl::name(report.powerResult,report.closedLoopPower));
    setProperty("Ath9kIntegratedINIStatus", passiveRXActive()?"passive-rx-capture-active":
                AR9287IntegratedINI::resultName(result));
    setProperty("Ath9kIntegratedINIStage", AR9287IntegratedINI::stageName(report.stage));
    setProperty("Ath9kIntegratedINIRows", static_cast<UInt64>(report.iniRows), 16);
    setProperty("Ath9kIntegratedINIBoardDigitalWrites",
                static_cast<UInt64>(report.digitalBoardWrites), 8);
    setProperty("Ath9kIntegratedINIAnalogWrites",
                static_cast<UInt64>(report.analogWrites), 8);
    setProperty("Ath9kIntegratedINIFailureValid", report.failureValid);
    setProperty("Ath9kIntegratedINILastAccessOffset",
                static_cast<UInt64>(report.lastAccessOffset), 32);
    if (report.failureValid)
        setProperty("Ath9kIntegratedINIFailedOffset",
                    static_cast<UInt64>(report.failedOffset), 32);
    else
        removeProperty("Ath9kIntegratedINIFailedOffset");
    setProperty("Ath9kIntegratedINIChannelMHz",
                static_cast<UInt64>(report.channelFrequencyMHz), 16);
    setProperty("Ath9kIntegratedINIC968OffValid", report.c968OffValid);
    if (report.c968OffValid)
        setProperty("Ath9kIntegratedINIC968Off", static_cast<UInt64>(report.c968PHYOff), 32);
    setProperty("Ath9kIntegratedINIC968OnValid", report.c968OnValid);
    if (report.c968OnValid)
        setProperty("Ath9kIntegratedINIC968On", static_cast<UInt64>(report.c968PHYOn), 32);
    setProperty("Ath9kIntegratedINIAGCComplete", report.agcCompleted);
    setProperty("Ath9kIntegratedINIIQValid", report.iqValid);
    setProperty("Ath9kIntegratedINIIQRetryPending", report.asyncIQ.report.iqRetryPending);
    setProperty("Ath9kIntegratedINIIQCompletions", static_cast<UInt64>(report.asyncIQ.report.iqCompletions),32);
    setProperty("Ath9kIntegratedINIIQTimeouts", static_cast<UInt64>(report.asyncIQ.report.iqTimeouts),32);
    setProperty("Ath9kIntegratedINIIQLastCompleteMs", static_cast<UInt64>(report.asyncIQ.report.iqLastCompleteMs),64);
    setProperty("Ath9kIntegratedINIAGCPolls", static_cast<UInt64>(report.agcPolls), 32);
    setProperty("Ath9kIntegratedINIInitialPHYOffConfirmed", report.initialPHYOffConfirmed);
    setProperty("Ath9kIntegratedINIPHYActiveConfirmed", report.phyActiveConfirmed);
    setProperty("Ath9kIntegratedINIPHYOffConfirmed", report.phyOffConfirmed);
    setProperty("Ath9kIntegratedINICalibrationStage", report.calibrationStage);
    setProperty("Ath9kIntegratedINICalibrationResult", report.calibrationResult);
    setProperty("Ath9kIntegratedININFStarted", report.nfStarted);
    setProperty("Ath9kIntegratedININFLoaded", report.nfLoaded);
    setProperty("Ath9kIntegratedININFMaxCCAProgrammed",
                report.asyncIQ.report.nfMaxCCAProgrammed);
    const auto &snapshot = report.asyncIQ.report.snapshot;
    setProperty("Ath9kIntegratedINIIQSnapshotValidMask",
                static_cast<UInt64>(snapshot.validMask), 32);
    setProperty("Ath9kIntegratedINIIQSnapshotElapsedMs",
                static_cast<UInt64>(snapshot.elapsedMs), 32);
    static const char *const snapshotNames[] = {
        "Ath9kIntegratedINIIQSnapshotAGC", "Ath9kIntegratedINIIQSnapshotPHYActive",
        "Ath9kIntegratedINIIQSnapshotCalMode", "Ath9kIntegratedINIIQSnapshotCCA0",
        "Ath9kIntegratedINIIQSnapshotCCA1", "Ath9kIntegratedINIIQSnapshotADCCTL",
        "Ath9kIntegratedINIIQSnapshotPLL", "Ath9kIntegratedINIIQSnapshotSleepClock",
        "Ath9kIntegratedINIIQSnapshotSynth", "Ath9kIntegratedINIIQSnapshotRXMask",
        "Ath9kIntegratedINIIQSnapshotCALMask", "Ath9kIntegratedINIIQSnapshotPHYMode",
        "Ath9kIntegratedINIIQSnapshotDiagSW", "Ath9kIntegratedINIIQSnapshotPHYTest",
        "Ath9kIntegratedINIIQSnapshotADCSerial",
        "Ath9kIntegratedINIIQSnapshotPowerI0", "Ath9kIntegratedINIIQSnapshotPowerQ0",
        "Ath9kIntegratedINIIQSnapshotIQCorr0", "Ath9kIntegratedINIIQSnapshotPowerI1",
        "Ath9kIntegratedINIIQSnapshotPowerQ1", "Ath9kIntegratedINIIQSnapshotIQCorr1"
    };
    static_assert(sizeof(snapshotNames)/sizeof(snapshotNames[0]) ==
                  AR9002PHYCalibrator::kSnapshotCount, "IQ snapshot property order");
    for (uint32_t i=0;i<AR9002PHYCalibrator::kSnapshotCount;++i) {
        if (snapshot.validMask & (1U<<i))
            setProperty(snapshotNames[i], static_cast<UInt64>(snapshot.values[i]), 32);
        else
            removeProperty(snapshotNames[i]);
    }
    if (snapshot.validMask & (1U<<AR9002PHYCalibrator::SnapshotAGC))
        setProperty("Ath9kIntegratedININFPendingAtIQSnapshot",
            (snapshot.values[AR9002PHYCalibrator::SnapshotAGC] & AR9002NoiseFloor::kNF)!=0);
    else
        removeProperty("Ath9kIntegratedININFPendingAtIQSnapshot");
    setProperty("Ath9kIntegratedINIIQElapsedMs", static_cast<UInt64>(report.iqElapsedMs), 32);
    setProperty("Ath9kIntegratedINICalibrationElapsedMs", static_cast<UInt64>(report.iqElapsedMs), 32);
    setProperty("Ath9kIntegratedINIIQLastRaw", static_cast<UInt64>(report.iqLastRaw), 32);
    setProperty("Ath9kIntegratedINIIQPending", report.asyncIQ.pending);
    setProperty("Ath9kIntegratedINIIQComplete", report.iqCompleted);
    setProperty("Ath9kIntegratedINIIQPolls", static_cast<UInt64>(report.iqPolls), 32);
    setProperty("Ath9kIntegratedINIIQChainsCorrected",
                static_cast<UInt64>(report.iqChainsCorrected), 8);
    setProperty("Ath9kIntegratedINIPLLSettled", report.pllSettled);
    setProperty("Ath9kIntegratedINIDeltaSlopeApplied", report.deltaSlopeApplied);
    setProperty("Ath9kIntegratedINISpurMitigationApplied", report.spurMitigationApplied);
    setProperty("Ath9kIntegratedINISpurSelected", report.spurSelected);
    setProperty("Ath9kIntegratedINIAsyncFIFOApplied", report.asyncFIFOApplied);
    setProperty("Ath9kIntegratedINIJTAGDisabled", report.jtagDisabled);
    setProperty("Ath9kIntegratedINIRFKillChecked", report.rfKillChecked);
    setProperty("Ath9kIntegratedINIRFKillBlocked", report.rfKillBlocked);
    setProperty("Ath9kIntegratedINIMACTimingApplied", report.macTimingApplied);
    setProperty("Ath9kIntegratedINIMACClockMHz", static_cast<UInt64>(report.macClockMHz), 32);
    setProperty("Ath9kIntegratedINIPowerApplied", report.powerApplied);
    setProperty("Ath9kIntegratedINIPowerResult", AR9287PowerControl::name(report.powerResult,report.closedLoopPower));
    setProperty("Ath9kIntegratedINIPowerClosedLoop",report.closedLoopPower);
    setProperty("Ath9kIntegratedINIPowerWrites", static_cast<UInt64>(report.powerWrites), 32);
    setProperty("Ath9kIntegratedINIPowerLimitTwiceDb", static_cast<UInt64>(report.powerScaledLimit), 32);
    setProperty("Ath9kIntegratedINIInitialPDADC", static_cast<UInt64>(report.initialPDADC), 32);
    setProperty("Ath9kIntegratedINITemperatureWaitingForTX", report.temperatureWaitingForTX);
    setProperty("Ath9kIntegratedINITemperatureCompensationApplied", report.temperatureCompensationApplied);
    setProperty("Ath9kIntegratedINIRFPrepared", report.rfChannelPrepared);
    setProperty("Ath9kIntegratedININFComplete", report.nfComplete);
    setProperty("Ath9kIntegratedININFSamples", static_cast<UInt64>(report.asyncIQ.report.nfSamples), 32);
    // Signed dBm are strings to avoid unsigned IORegistry wraparound.
    char nf[80];
    snprintf(nf,sizeof(nf),"%d,%d",report.asyncIQ.report.nfMeasured[0],report.asyncIQ.report.nfMeasured[1]);
    setProperty("Ath9kIntegratedININFMeasuredDbm", nf);
    snprintf(nf,sizeof(nf),"%d,%d",report.asyncIQ.report.nfFiltered[0],report.asyncIQ.report.nfFiltered[1]);
    setProperty("Ath9kIntegratedININFFilteredDbm", nf);
    setProperty("Ath9kIntegratedINICleanupFailed", report.cleanupFailed);
    setProperty("Ath9kIntegratedINICleanupFailedOffset", static_cast<UInt64>(report.cleanupFailedOffset), 32);
    setProperty("Ath9kIntegratedINIPreparationPassed", report.preparationPassed);
    setProperty("Ath9kIntegratedINIPreRXPreparationPassed", report.preRXPreparationPassed);
    setProperty("Ath9kIntegratedINIIQDeferredUntilRX", report.asyncIQ.report.iqDeferredUntilRX);
    setProperty("Ath9kIntegratedINIIQTriggerAttempted", report.asyncIQ.report.iqTriggerAttempted);
    setProperty("Ath9kPassiveRXPreparationComplete", report.preRXPreparationPassed);
    setProperty("Ath9kPassiveRXNextStageBlocker", report.preRXPreparationPassed ?
                (passiveRXPrepared() ? "awaiting-live-rx" : "passive-rx-not-prepared") : "rf-calibration-not-validated");
    AR9002PassiveRXGate::Conditions rx;
    rx.eepromValidated=_boardCalibrationValid;
    rx.boardValuesApplied=report.digitalBoardWrites==16;
    rx.olcApplied=report.analogWrites==(report.closedLoopPower?3U:4U) && report.powerApplied;
    rx.channelProgrammed=report.rfChannelPrepared;
    rx.powerCalibrationApplied=report.powerApplied;
    rx.txPermanentlyInhibited=true;
    rx.calibrationComplete=report.agcCompleted && report.iqValid && report.nfComplete &&
                           !report.failureValid && !report.cleanupFailed;
    rx.initialAGCAndNFComplete=report.preRXPreparationPassed;
    rx.iqDeferredUntilRX=report.asyncIQ.report.iqDeferredUntilRX;
    rx.phyActive=report.phyActiveConfirmed && !report.phyOffAttempted;
    rx.ringDMA32Mapped=passiveRXPrepared();
    rx.interruptHandlerReady=passiveRXPrepared();
    rx.dmaStopCanBeVerified=passiveRXActive();
    setProperty("Ath9kPassiveRXBlocker", AR9002PassiveRXGate::name(AR9002PassiveRXGate::evaluate(rx)));
    setProperty("Ath9kIntegratedINITXEnabled", stationTXOperational());
    setProperty("Ath9kIntegratedINIDMAReady", passiveRXActive());
    setProperty("Ath9kIntegratedINIHardwareCalibrated", passiveRXActive() &&
        report.agcCompleted && report.nfComplete && report.iqValid &&
        !report.failureValid && !report.cleanupFailed);
    // There is no trustworthy inverse for the analog shift sequence. Even a
    // seemingly successful run is quarantined and requires a cold reset.
    if (report.anyWrite && !_integratedAsyncPending && !_operationalRecoverable) {
        _recoveryUncertain = true;
        _hardwareLifecycle.recoveryUncertain();
        setProperty("Ath9kRecoveryState", "integrated-ini-power-cycle-required");
        setProperty("Ath9kIntegratedINIPowerCycleRequired", true);
    }
    if (passiveRXActive()) {
        setProperty("Ath9kRecoveryState", "passive-rx-capture-in-progress");
        return;
    }
    if (_integratedAsyncPending) {
        setProperty("Ath9kRecoveryState", "initial-calibration-in-progress");
        return;
    }
    IOLog("Ath9kMac: AR9287 integrated INI %s stage=%s ini=%u digital=%u analog=%u PHYoff=%s; %s\n",
          AR9287IntegratedINI::resultName(result),
          AR9287IntegratedINI::stageName(report.stage),
          static_cast<unsigned>(report.iniRows),
          static_cast<unsigned>(report.digitalBoardWrites),
          static_cast<unsigned>(report.analogWrites),
          report.phyOffConfirmed ? "yes" : "not-probed-or-unverified",
          report.anyWrite ? (_operationalRecoverable ? "verified stop; fresh reset required" :
              "cold power cycle before retry") : "no INI writes; idle proof required before retry");
}


void Ath9kPCIDevice::iqTimerCallback(OSObject *owner, IOTimerEventSource *sender)
{
    (void)sender;
    Ath9kPCIDevice *dev = OSDynamicCast(Ath9kPCIDevice, owner);
    if (dev) dev->continueIntegratedIQ();
}

void Ath9kPCIDevice::continueIntegratedIQ()
{
    using namespace Ath9k;
    if(_resetReinitPending){
        _resetReinitPending=false;
        if(!_passivePowerBlocked&&!_recoveryUncertain&&!completeOperationalReset(_pendingResetSREV)){
            failDMAReset("rx-dma-reinitialization-failed");
        }
        return;
    }
    if(_recoveryPending){_recoveryPending=false;
        if(!_passivePowerBlocked)(void)resumeOperationalRX();
        return;
    }
    if (passiveRXActive()) {servicePassiveRX(false);return;}
    if (!_integratedAsyncPending || !_integratedRunning || !_iqTimer) return;
    const AR9287IntegratedINI::Bus bus{this,integratedRead32,integratedWrite32,powerDelay,integratedNowMs};
    const auto result = AR9287IntegratedINI::pollCalibration(bus,_iqIntegratedReport);
    if (result==AR9287IntegratedINI::Result::PHYCalibrationPending) {
        // Do not churn IORegistry on every 20-ms timer tick.
        if (_iqIntegratedReport.iqElapsedMs-_integratedPublishedElapsedMs >= 1000U) {
            _integratedPublishedElapsedMs=_iqIntegratedReport.iqElapsedMs;
            publishIntegratedINIReport(_iqIntegratedReport);
        }
        if (_iqTimer->setTimeoutMS(AR9002PHYCalibrator::kAsyncIQTickMs)==kIOReturnSuccess)
            return;
        setProperty("Ath9kIntegratedINIIQTimerSchedulingFailed", true);
        (void)AR9287IntegratedINI::cancelCalibration(bus,_iqIntegratedReport);
    }
    if (result==AR9287IntegratedINI::Result::PreRXReadyPHYActive) {
        if (startPassiveRX()) {
            publishIntegratedINIReport(_iqIntegratedReport);publishPassiveRX();return;
        }
        // A failed handoff still owns the PHY until cleanup finishes.
        if (!_iqIntegratedReport.phyOffAttempted && _integratedRunning)
            (void)AR9287IntegratedINI::phyOff(bus,_iqIntegratedReport);
    }
    _integratedAsyncPending=false;
    _integratedRunning=false;
    _integratedPHYAuthorized=false;
    _integratedCalAuthorized=false;
    publishIntegratedINIReport(_iqIntegratedReport);
    if (getProperty("Ath9kExperimentalAR9287PassiveRX")==kOSBooleanTrue) publishPassiveRX();
    IOLog("Ath9kMac: asynchronous AR9287 calibration: %s, elapsed=%u ms; cold power cycle needed\n",
          AR9287IntegratedINI::resultName(_iqIntegratedReport.result),
          static_cast<unsigned>(_iqIntegratedReport.iqElapsedMs));
}

IOReturn Ath9kPCIDevice::stopIntegratedIQAction(OSObject *owner,
                                              void *, void *, void *, void *)
{
    // Private action: stopIntegratedIQ() always supplies this as the target.
    // runAction() serializes this action with the IQ timer callback. Disable
    // and cancel the timer before opening the gate or releasing BAR0.
    auto *dev = static_cast<Ath9kPCIDevice *>(owner);
    dev->_recoveryPending=false;
    dev->_resetReinitPending=false;
    if (dev->_iqTimer) {
        dev->_iqTimer->disable();
        dev->_iqTimer->cancelTimeout();
    }
    dev->stopPassiveRX("service-stopped");
    if (dev->_integratedAsyncPending) {
        const Ath9k::AR9287IntegratedINI::Bus bus{
            dev, integratedRead32, integratedWrite32, powerDelay, integratedNowMs
        };
        (void)Ath9k::AR9287IntegratedINI::cancelCalibration(bus, dev->_iqIntegratedReport);
        dev->_integratedAsyncPending = false;
        dev->publishIntegratedINIReport(dev->_iqIntegratedReport);
    }
    dev->_integratedRunning = false;
    dev->_integratedPHYAuthorized = false;
    dev->_integratedCalAuthorized = false;
    return kIOReturnSuccess;
}

void Ath9kPCIDevice::stopIntegratedIQ()
{
    // Remove outside the workloop gate: remove() waits for an executing
    // interest callback, which may itself be waiting for that same gate.
    if (_passivePowerNotifier) {
        _passivePowerNotifier->remove();_passivePowerNotifier=nullptr;
    }
    if (_iqWorkLoop) {
        // IOWorkLoop::closeGate/openGate are protected. The public runAction
        // API holds that same recursive gate while our stop action executes.
        (void)_iqWorkLoop->runAction(&Ath9kPCIDevice::stopIntegratedIQAction, this);
    } else {
        // Partial initialization: no workloop means no attached timer callback.
        (void)stopIntegratedIQAction(this, nullptr, nullptr, nullptr, nullptr);
    }
    releasePassiveRX();
    if (_iqTimer) {
        if (_iqWorkLoop) _iqWorkLoop->removeEventSource(_iqTimer);
        _iqTimer->release();
        _iqTimer=nullptr;
    }
    if (_iqWorkLoop) {_iqWorkLoop->release();_iqWorkLoop=nullptr;}
}
