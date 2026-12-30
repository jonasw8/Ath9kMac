// PCI-owned recovery, shutdown and power transitions. Never assume that
// an opaque PHY register can be restored by replaying its MMIO readback.
#include "Ath9kPCIDevice.hpp"
#include "../Hardware/Families/AR9002/AR9002PowerOn.hpp"
#include "../Hardware/Families/AR9002/AR9002PLL.hpp"
#include "../Hardware/Families/AR9002/AR9002Reset.hpp"
#include <IOKit/IOLib.h>

void Ath9kPCIDevice::releasePowerOn()
{
    if (_fullJournal && _fullJournalCount && !_recoveryUncertain) {
        Ath9k::AR9287FullBringup::Report report;
        report.armed = _fullJournalCount;
        report.surveyEnabled = _fullSurveyEnabled;
        const Ath9k::AR9287FullBringup::Bus bus = {
            this, fullRead32, fullArm, fullWrite32, fullRestore32, powerDelay
        };
        const bool restored = Ath9k::Ath9kHAL::restoreAR9287(bus, _fullJournal, report);
        setProperty("Ath9kFullBringupStopRestoreVerified", restored);
        setProperty("Ath9kFullBringupStopRollbackUnsafeSnapshotsSkipped",
                    static_cast<UInt64>(report.rollbackUnsafeSnapshotsSkipped), 16);
        if (!restored) {
            _recoveryUncertain = true;
            _hardwareLifecycle.recoveryUncertain();
        } else {
            _hardwareLifecycle.endDiagnostic(true);
        }
        setProperty("Ath9kFullBringupStopRestoredCount", static_cast<UInt64>(report.restored), 16);
        setProperty("Ath9kFullBringupStopRestoredWithoutReadback",
                    static_cast<UInt64>(report.restoredUnverified), 16);
        setProperty("Ath9kFullBringupStopRollbackFailureCaptured", report.rollbackFailureCaptured);
        if (report.rollbackFailureCaptured) {
            setProperty("Ath9kFullBringupStopRollbackFailOffset",
                        static_cast<UInt64>(report.rollbackFailureOffset), 32);
            setProperty("Ath9kFullBringupStopRollbackFailExpected",
                        static_cast<UInt64>(report.rollbackFailureExpected), 32);
            setProperty("Ath9kFullBringupStopRollbackFailReadValid",
                        report.rollbackFailureObservedValid);
            if (report.rollbackFailureObservedValid)
                setProperty("Ath9kFullBringupStopRollbackFailObserved",
                            static_cast<UInt64>(report.rollbackFailureObserved), 32);
        }
        IOLog("Ath9kMac: full INI/chain/synth restore on stop: %s (%u/%u); analog registers cannot be readback-verified and effects may persist\n",
              restored ? "digital-verified" : "FAILED",
              static_cast<unsigned>(report.restored),
              static_cast<unsigned>(_fullJournalCount));
    }
    if (_recoveryUncertain) {
        _hardwareLifecycle.recoveryUncertain();
        // The legacy code used to silently free the journal AND continue
        // restoring power/PLL/RTC, falsely implying a clean reset. Instead,
        // quarantine the PCI owner for the rest of its lifetime. We still
        // must free allocations/unmap BAR on IOService::stop; hardware state
        // cannot be guaranteed after teardown and requires a cold power cycle.
        setProperty("Ath9kRecoveryState", "unknown-device-state-power-cycle-required");
        setProperty("Ath9kFullBringupStopRestoreVerified", false);
        setProperty("Ath9kFullBringupStopJournalAbandoned",
                    static_cast<UInt64>(_fullJournalCount), 16);
        IOLog("Ath9kMac: WARNING: hardware recovery UNVERIFIED on detach; avoiding further PLL/RTC writes, power cycle required\n");
        _fullJournalCount = 0;
        _fullSurveyEnabled = false;
        if (_fullJournal) {
            IOFree(_fullJournal, sizeof(Ath9k::AR9287FullBringup::JournalEntry) *
                             Ath9k::AR9287FullBringup::kJournalCapacity);
            _fullJournal = nullptr;
        }
        if (_powerMap) {
            _powerMap->release();
            _powerMap = nullptr;
        }
        _powerOnTouched = false;
        return;
    }
    _fullJournalCount = 0;
    _fullSurveyEnabled = false;
    if (_fullJournal) {
        IOFree(_fullJournal, sizeof(Ath9k::AR9287FullBringup::JournalEntry) *
                             Ath9k::AR9287FullBringup::kJournalCapacity);
        _fullJournal = nullptr;
    }
    const auto abandon=[&](const char *stage,uint32_t offset){
        _recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();
        setProperty("Ath9kRecoveryState","unknown-device-state-power-cycle-required");
        setProperty("Ath9kDiagnosticRestoreVerified",false);
        setProperty("Ath9kDiagnosticRestoreFailedStage",stage);
        setProperty("Ath9kDiagnosticRestoreFailedOffset",static_cast<UInt64>(offset),32);
        _chainRestoreArmed=_iniModeRestoreArmed=_addacRestoreArmed=_phyRestoreArmed=_pllRestoreArmed=false;
        _iniModeRestoreCount=0;_powerOnTouched=false;
        if(_powerMap){_powerMap->release();_powerMap=nullptr;}
        IOLog("Ath9kMac: diagnostic restore failed at %s (%08x); further PLL/RTC writes inhibited\n",stage,offset);
    };
    const bool armed=_chainRestoreArmed||_iniModeRestoreArmed||_addacRestoreArmed||
        _phyRestoreArmed||_pllRestoreArmed||_powerOnTouched;
    if(armed&&(!_powerMap||!_pci||!(_pci->configRead16(kIOPCIConfigCommand)&2U))){
        abandon("pci-memory-unavailable",0);return;
    }
    const auto restoreOne=[&](auto read,auto write,uint32_t offset,uint32_t before){
        uint32_t observed=0;
        return write(this,offset,before)&&read(this,offset,&observed)&&observed==before;
    };
    if(_chainRestoreArmed){
        for(size_t i=Ath9k::AR9287ChainmaskTest::kRegisterCount;i;--i){
            const auto offset=Ath9k::AR9287ChainmaskTest::kOffsets[i-1];
            if(!restoreOne(chainRead32,chainRestore32,offset,_chainPrevious[i-1])){abandon("chainmask",offset);return;}
        }
    }
    _chainRestoreArmed=false;
    if(_iniModeRestoreArmed){
        if(_iniModeRestoreCount>Ath9k::AR9287INIModeWrite::kSampleCount){abandon("ini-count-invalid",0);return;}
        for(size_t i=_iniModeRestoreCount;i;--i){
            const auto offset=Ath9k::AR9287INIModeWrite::kSamples[i-1].registerOffset;
            if(!restoreOne(iniModeRead32,iniModeRestore32,offset,_iniModePrevious[i-1])){abandon("ini-mode",offset);return;}
        }
    }
    _iniModeRestoreArmed=false;_iniModeRestoreCount=0;
    if(_addacRestoreArmed){
        if(!restoreOne(addacRead32,addacRestore32,Ath9k::AR9287ADDAC::kADCSerialControl,_addacPreviousSelector)){
            abandon("addac-selector",Ath9k::AR9287ADDAC::kADCSerialControl);return;}
        if(!restoreOne(addacRead32,addacRestore32,Ath9k::AR9287ADDAC::kPHYBase,_addacPreviousPHY)){
            abandon("addac-phy",Ath9k::AR9287ADDAC::kPHYBase);return;}
    }
    _addacRestoreArmed=false;
    if(_phyRestoreArmed&&!restoreOne(phyRead32,phyRestore32,Ath9k::AR9287PHYWrite::kPHYBase,_phyPreviousValue)){
        abandon("phy-select",Ath9k::AR9287PHYWrite::kPHYBase);return;
    }
    _phyRestoreArmed=false;
    if(_pllRestoreArmed){
        if(!restoreOne(powerRead32,pllRestore32,Ath9k::AR9002PLL::kRTCSleepClock,_pllPreviousClock)){
            abandon("pll-clock",Ath9k::AR9002PLL::kRTCSleepClock);return;}
        if(!restoreOne(powerRead32,pllRestore32,Ath9k::AR9002Reset::kRTCPLLControl,_pllPreviousControl)){
            abandon("pll-control",Ath9k::AR9002Reset::kRTCPLLControl);return;}
    }
    _pllRestoreArmed=false;
    if(_powerOnTouched){
        const Ath9k::AR9002PowerOn::Bus bus={this,powerRead32,powerWrite32,powerDelay};
        Ath9k::AR9002PowerOn::Report report;
        if(Ath9k::AR9002PowerOn::shutdown(bus,report)!=Ath9k::AR9002PowerOn::Result::ShutDown){
            abandon("rtc-shutdown",Ath9k::AR9002Reset::kRTCReset);return;
        }
    }
    _powerOnTouched=false;
    if(armed)setProperty("Ath9kDiagnosticRestoreVerified",true);
    if(_powerMap){_powerMap->release();_powerMap=nullptr;}
}
