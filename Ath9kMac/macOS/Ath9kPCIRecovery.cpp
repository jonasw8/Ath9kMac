#include "Ath9kRuntime.hpp"

namespace {
constexpr uint32_t kPCURXStateMask=0x01f00000;
constexpr uint32_t kStalledPCURXState=0x00900000;
constexpr uint32_t kRXDrainCommand=Ath9k::AR9002LegacyRX::kRXDisable|Ath9k::AR9002LegacyRX::kRXEnable;

bool knownRXStopForReset(const E::State &s){
    return s.resetRequired&&s.failedDuringStop&&
        !strcmp(s.failedOperation,"dma-reset-required");
}

bool verifiedStalledPCUStop(const E::Bus &bus,const E::State &s){
    if(!s.stopCommandValid||!s.stopDMAStatusValid||!s.stopObservationValid||
       (s.stopCommand&kRXDrainCommand)!=kRXDrainCommand||
       (s.stopObservation&kPCURXStateMask)!=kStalledPCURXState)return false;
    // The AR9287 can leave PCU RX busy with RXE and DMADBG_7 stuck.
    // Confirm the stop guards after BME is off before allowing a MAC reset.
    uint32_t command=0,dma=0,observation=0,diag=0,macFilter=0,phyFilter=0,rxConfig=0;
    constexpr uint32_t guard=E::kRXGuard|E::kNoACKCTS;
    return E::read(bus,0x0008,command)&&(command&kRXDrainCommand)==kRXDrainCommand&&
        E::read(bus,0x00fc,dma)&&(dma&0x7f0U)==0x1c0U&&
        E::read(bus,0x806c,observation)&&
        (!(observation&kPCURXStateMask)||(observation&kPCURXStateMask)==kStalledPCURXState)&&
        E::read(bus,0x8048,diag)&&(diag&guard)==guard&&
        E::read(bus,0x803c,macFilter)&&!macFilter&&E::read(bus,0x810c,phyFilter)&&!phyFilter&&
        E::read(bus,0x0034,rxConfig)&&!(rxConfig&0x10U);
}
}

void Ath9kPCIDevice::quiesceForPower(){
    controlPowerSuspend();_recoveryPending=false;
    if(_devicePowerOn){
        // This workloop turn runs before D3 acknowledgement. The exact known
        // RX stop signature may be reset/proved here while BAR is accessible.
        // No INI, descriptor reuse or RX restart is scheduled by this mode.
        if(!_systemSleeping&&!_passivePowerBlocked)stopPassiveRX("power-suspend",PassiveStopMode::PowerSuspend);
        (void)stopIntegratedIQAction(this,nullptr,nullptr,nullptr,nullptr);
    }
    _passivePowerBlocked=true;
}
IOReturn Ath9kPCIDevice::passivePowerAction(OSObject *owner,void *,void *,void *,void *) {
    auto *d=static_cast<Ath9kPCIDevice *>(owner);
    d->quiesceForPower();d->_systemSleeping=true;
    d->setProperty("Ath9kPassiveRXPowerTransitionBlocked",true);
    return kIOReturnSuccess;
}

IOReturn Ath9kPCIDevice::passivePowerNotice(void *target,void *,UInt32 message,
    IOService *,void *argument,vm_size_t) {
    auto *d=static_cast<Ath9kPCIDevice *>(target);
    if(message==kIOMessageSystemHasPoweredOn && d && d->_iqWorkLoop)
        return d->_iqWorkLoop->runAction(&Ath9kPCIDevice::resumePowerAction,d);
    if (message==kIOMessageSystemWillSleep || message==kIOMessageSystemWillPowerOff ||
        message==kIOMessageSystemWillRestart) {
        if (d && d->_iqWorkLoop)
            (void)d->_iqWorkLoop->runAction(&Ath9kPCIDevice::passivePowerAction,d);
        // Priority interest uses IOPowerStateChangeNotification. Cleanup is
        // synchronous; zero requests no deferred acknowledgement/time delay.
        if (argument && message==kIOMessageSystemWillSleep)
            static_cast<IOPowerStateChangeNotification *>(argument)->returnValue=0;
    }
    return kIOReturnSuccess;
}

bool Ath9kPCIDevice::resumeRead32(void *ctx,uint32_t off,uint32_t *v){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);
    return d&&d->_devicePowerOn&&!d->_systemSleeping&&d->_resumeResetAuthorized&&d->_pci&&d->_powerMap&&
        (d->_pci->configRead16(kIOPCIConfigCommand)&6U)==2U&&
        Ath9k::Ath9kKernelMMIO::read32(d->_powerMap,off,v)&&
        !Ath9k::AR9002RXPreflight::suspicious(*v);
}

bool Ath9kPCIDevice::resumeWrite32(void *ctx,uint32_t off,uint32_t v){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    if(!d||!d->_resumeResetAuthorized||d->_recoveryUncertain||!r||r->active||
        !d->_pci||!d->_powerMap)return false;
    const bool stopped=r->engine.stopped&&!r->retainedForSafety;
    const bool resetCandidate=(r->engine.resetRequired&&r->txStopVerified)||
        (r->txPendingReset&&((r->engine.stopped&&!r->engine.failure)||knownRXStopForReset(r->engine))&&
         T::resettablePending(r->latestTXStopReport))||
        (r->cleanResetRequested&&r->engine.stopped&&!r->engine.failure&&r->txStopVerified);
    const bool isolated=d->_dmaResetAuthorized&&r->retainedForSafety&&resetCandidate&&
        r->engine.busMasterOff&&r->engine.interruptsOff&&(r->engine.pcuIdle||r->stalledPCUResetAuthorized);
    if(!stopped&&!isolated)return false;
    if((d->_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U)return false;
    const bool phyOff=d->_dmaResetAuthorized&&off==E::kPHYActive&&v==0;
    if(!phyOff&&!Ath9k::AR9002PowerOn::allowedWrite(off,v)&&!Ath9k::AR9002WarmReset::allowedWrite(off,v)&&
        !Ath9k::AR9002PLL::allowedWrite(off,v))return false;
    return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,v);
}

bool Ath9kPCIDevice::resetOperationalHardware(uint32_t &raw,bool verifyDMA){
    const Ath9k::AR9002PowerOn::Bus bus{this,resumeRead32,resumeWrite32,powerDelay};
    Ath9k::AR9002PowerOn::Report power;
    const auto powered=Ath9k::AR9002PowerOn::powerOn(bus,power);
    Ath9k::AR9002WarmReset::Report reset;
    uint32_t pll=0,clock=0;
    bool ok=(powered==Ath9k::AR9002PowerOn::Result::PoweredOn||
        powered==Ath9k::AR9002PowerOn::Result::AlreadyAwake)&&
        Ath9k::AR9002WarmReset::run(bus,reset)==Ath9k::AR9002WarmReset::Result::Complete&&
        resumeWrite32(this,Ath9k::AR9002Reset::kRTCPLLControl,Ath9k::AR9002Reset::kPll2G20);
    if(ok&&verifyDMA){
        auto *r=_passiveRX;uint32_t pcu=0,ier=1,async=1,sync=1;
        ok=resumeRead32(this,0x0008,&r->dmaResetProofCommand)&&
            resumeRead32(this,0x00fc,&r->dmaResetProofDMA)&&
            resumeRead32(this,0x0840,&r->dmaResetProofTXEnabled)&&
            T::pending({this,resumeRead32,resumeWrite32,passiveBusMaster,powerDelay},r->dmaResetProofTXPending,15)&&
            resumeRead32(this,0x806c,&pcu)&&resumeRead32(this,E::kIER,&ier)&&
            resumeRead32(this,E::kAsyncEnable,&async)&&resumeRead32(this,E::kSyncEnable,&sync)&&
            !(r->dmaResetProofCommand&Ath9k::AR9002LegacyRX::kRXEnable)&&
            (r->dmaResetProofDMA&0x7f0U)!=0x1c0U&&!(r->dmaResetProofTXEnabled&0x3ffU)&&
            !r->dmaResetProofTXPending&&!(pcu&kPCURXStateMask)&&!ier&&!async&&!sync;
        // A MAC reset alone need not turn off the baseband. Full INI must
        // begin with a physically confirmed inactive PHY, never by assumption.
        uint32_t phy=1;
        if(ok)ok=resumeWrite32(this,E::kPHYActive,0)&&resumeRead32(this,E::kPHYActive,&phy)&&phy==0;
    }
    if(ok){powerDelay(this,Ath9k::AR9002PLL::kSettleUs);
        ok=resumeRead32(this,Ath9k::AR9002Reset::kRTCPLLControl,&pll)&&pll==Ath9k::AR9002Reset::kPll2G20&&
            resumeWrite32(this,Ath9k::AR9002PLL::kRTCSleepClock,Ath9k::AR9002PLL::kForceDerivedClock)&&
            resumeRead32(this,Ath9k::AR9002PLL::kRTCSleepClock,&clock)&&clock==Ath9k::AR9002PLL::kForceDerivedClock&&
            resumeRead32(this,0x4020,&raw)&&Ath9k::isAR9287(Ath9k::decodeSREV(raw));
    }
    return ok;
}

bool Ath9kPCIDevice::verifyOperationalIdle(){
    if(!_pci||!_powerMap||!_devicePowerOn||_systemSleeping||_passivePowerBlocked||_recoveryUncertain||
       (_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U)return false;
    const uint32_t checks[][2]={{0x0008,Ath9k::AR9002LegacyRX::kRXEnable},{0x0840,0x3ffU},
        {0x0a00,3U},{0x0a04,3U},{0x0a08,3U},{0x0a0c,3U},{0x806c,0x01f00000U},{E::kIER,0xffffffffU},
        {E::kAsyncEnable,0xffffffffU},{E::kSyncEnable,0xffffffffU},{E::kPHYActive,0xffffffffU}};
    for(const auto &check:checks){uint32_t value=0;
        if(!Ath9k::Ath9kKernelMMIO::read32(_powerMap,check[0],&value)||
           Ath9k::AR9002RXPreflight::suspicious(value)||(value&check[1]))return false;}
    uint32_t dma=0;
    return Ath9k::Ath9kKernelMMIO::read32(_powerMap,0x00fc,&dma)&&
        !Ath9k::AR9002RXPreflight::suspicious(dma)&&(dma&0x7f0U)!=0x1c0U;
}
bool Ath9kPCIDevice::completeOperationalReset(uint32_t raw){
    auto *r=_passiveRX;
    if(!r||r->active||r->lease||!r->engine.stopped||r->retainedForSafety||_recoveryUncertain||
        _resetGeneration==UINT32_MAX)return false;
    // This is a fresh full reset/programming session, never an inverse replay
    // of opaque analog values. Reuse mappings only after the verified stop.
    if(!_hardwareLifecycle.resetVerified(true,r->engine.stopped))return false;
    ++_resetGeneration;r->engine=E::State();r->attempted=false;r->stationConfigured=false;r->programmedAID=0;
    r->linkRXRateKbps=r->linkTXRateKbps=0;
    r->hardwareKeys.invalidate();r->txFIFO.programmed=false; // Preserve learned level, invalidate pre-reset readback.
    r->programmedSlot=r->programmedCWMin=0;
    r->txQueues=1;r->activeTXQueue=0;r->wmmConfigured=false;r->scheduler=Ath9k::WMM::Scheduler();
    r->powerSave.reset();r->radioDozing=r->stationPowerBit=r->stationPowerTimers=false;
    r->stationPowerScheduleGeneration=0;
    for(auto &valid:r->edcaValid)valid=false;
    r->adcDC=Ath9k::AR9287ADCDC::State();r->calibrationRXBase=r->validFrames;r->cursor=0;r->iqStarted=false;r->nextIQMs=0;r->nfWaiting=r->iqWaitingForNF=false;
    r->heldDescriptor=R::noDescriptor;r->tailDescriptor=R::count-1;r->periodicNF=N::PeriodicLoad();
    r->rxDiscardUntilEnd=false;r->rxEvidenceMs=r->rxStallSinceMs=0;r->rxStallSamples=0;
    r->nfDeadlineMs=0;r->txCount=0;r->txHead=0;r->txBlocked=false;r->temperatureDue=false;
    r->txStopReport=T::StopReport();r->latestTXStopReport=T::StopReport();
    r->rateControl=LRC::State();r->htRateControl.reset();r->reorder.reset();r->blockAck.reset();r->txBAProgressMask=0;r->txBAProgressPending=false;r->htRuntimeConfigured=false;r->txAggregate=false;r->inFlightRates=LRC::Plan();
    r->txBatchCount=r->txBatchDone=0;
    r->stationStatePublished=false;
    r->station.disable();if(_networkEnabled)r->station.enable();
    bzero(r->bytes,R::totalBytes);
    for(size_t i=0;i<R::count;++i)memcpy(r->descriptor(i),&r->images[i],sizeof(r->images[i]));
    if(r->command->synchronize(kIODirectionOut)!=kIOReturnSuccess){_recoveryUncertain=true;return false;}
    OSSynchronizeIO();
    _integratedAttempted=false;_integratedRunning=false;_integratedAsyncPending=false;
    _passivePowerBlocked=false;_operationalRecoverable=false;
    _iqTimer->enable();setProperty("Ath9kPassiveRXPowerTransitionBlocked",false);
    setProperty("Ath9kAR9002WarmResetStatus","warm-reset-complete");
    setProperty("Ath9kAR9002PLLStatus","pll-registers-verified");
    setProperty("Ath9kIntegratedINIPowerCycleRequired",false);
    runIntegratedINI(Ath9k::decodeSREV(raw));
    const auto &a=_iqIntegratedReport;
    if(!_integratedAsyncPending&&_control&&_control->owned&&a.result==I::Result::InvalidBoard&&
       !a.anyWrite&&!a.failureValid&&!a.cleanupFailed&&verifyOperationalIdle()){
        // A software plan rejection before INI writes is not an RX DMA fault.
        // Fresh readback must prove BOTH engines/IRQ/PCI/PHY idle before making
        // the adapter available for a later explicit request on another channel.
        if(!_hardwareLifecycle.stop())return false;
        r->engine=E::State();r->engine.stopped=r->engine.dmaIdle=r->engine.pcuIdle=true;
        r->engine.busMasterOff=r->engine.interruptsOff=true;r->txStopVerified=true;
        r->dmaResetRestartPending=false;r->status="channel-plan-rejected-idle-verified";
        _operationalRecoverable=true;_iqTimer->cancelTimeout();
        controlFailure("channel-plan-rejected");
        setProperty("Ath9kRecoveryState","channel-plan-rejected-idle-verified");
        publishPassiveRX();return true; // Handled rejection; never schedules RX.
    }
    return _integratedAsyncPending;
}

bool Ath9kPCIDevice::resumeOperationalRX(){
    auto *r=_passiveRX;
    if(!r||(!r->stationRequested&&!(_control&&_control->owned))||!_operationalRecoverable||
        !_devicePowerOn||_systemSleeping||r->active||r->lease||
        !r->engine.stopped||r->retainedForSafety||_recoveryUncertain||!_pci||!_powerMap||
        _resetGeneration==UINT32_MAX)return false;
    _passivePowerBlocked=false;
    _pci->setMemoryEnable(true);if(!passiveBusMaster(this,false))return false;
    // Restore the AR9287 D0/ASPM hang workarounds before touching RTC/MAC.
    if(_devicePMRegistered&&!configurePCIePower(false)){
        _operationalRecoverable=false;
        setProperty("Ath9kRecoveryState","pcie-d0-setup-failed-power-cycle-required");return false;}
    _resumeResetAuthorized=true;uint32_t raw=0;
    const bool ok=resetOperationalHardware(raw,false);_resumeResetAuthorized=false;
    if(!ok){_operationalRecoverable=false;_recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();
        setProperty("Ath9kRecoveryState","resume-reset-failed-power-cycle-required");return false;}
    if(_control&&_control->owned){
        // A fresh timer stack owns INI/board preparation, as in DMA recovery.
        _pendingResetSREV=raw;_resetReinitPending=true;_iqTimer->enable();
        if(_iqTimer->setTimeoutMS(1)==kIOReturnSuccess)return true;
        _resetReinitPending=false;_recoveryUncertain=true;return false;
    }
    return completeOperationalReset(raw);
}

void Ath9kPCIDevice::requestRuntimeRecovery(const char *reason){
    auto *r=_passiveRX;
    if(!r||!r->active||!r->lease||!r->stationRequested||_passivePowerBlocked||
        _recoveryUncertain||r->retainedForSafety||r->engine.failure){
        stopPassiveRX("runtime-recovery-ineligible");return;
    }
    ++r->runtimeRecoveryRequests;r->runtimeRecoveryReason=reason;
    r->txBlocked=true;
    _iqIntegratedReport.asyncIQ.report.iqValid=false;_iqIntegratedReport.iqValid=false;
    _iqIntegratedReport.preparationPassed=false;
    if(r->interrupt)r->interrupt->disable();
    // Preserve the lease while isolating BOTH engines. A failed TX abort
    // does not quarantine prematurely: first attempt RX/IRQ/PCI isolation,
    // then admit only a clean stop or the two known exact DMA signatures.
    const bool txSafe=stopStationTX(false);
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    const bool stopped=E::stop(bus,r->engine);r->lastRecycleStopVerified=stopped;
    if((txSafe&&stopped&&!r->engine.failure)||r->engine.resetRequired||
        T::resettablePending(r->latestTXStopReport)){
        if(recoverRXDMA(true))return;
    }
    // An access/restore/isolation fault or exhausted reset budget remains
    // fatal. Never turn a failed proof into permission to rewrite DMA.
    r->retainedForSafety=true;
    stopPassiveRX("runtime-recovery-isolation-or-budget-failed");
    _recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();
    setProperty("Ath9kRecoveryState","runtime-recovery-failed-power-cycle-required");
    publishIntegratedINIReport(_iqIntegratedReport);publishPassiveRX();
}

bool Ath9kPCIDevice::recoverRXDMA(bool allowCleanStop,PassiveStopMode mode){
    auto *r=_passiveRX;
    const bool rxSignature=r&&knownRXStopForReset(r->engine);
    const bool txPending=r&&((r->engine.stopped&&!r->engine.failure)||rxSignature)&&!r->txStopVerified&&
        T::resettablePending(r->latestTXStopReport);
    const bool rxStuck=rxSignature&&(r->txStopVerified||txPending);
    const bool cleanStopped=allowCleanStop&&r&&r->engine.stopped&&!r->engine.failure&&r->txStopVerified;
    const bool power=mode==PassiveStopMode::PowerSuspend;
    const bool runtimeTXFailure=mode==PassiveStopMode::RuntimeTXFailure;
    const bool controlled=(mode==PassiveStopMode::ControlRetune||mode==PassiveStopMode::ControlIdle)&&_control&&_control->owned;
    // An already configured station owns its mapped TX queues. A planned
    // retune/disconnect may observe the same exact pending=1 quiet-abort
    // signature accepted by runtime recovery, also together with RX 0x1c0.
    // Passive-only scans and power suspend keep their RX-only exception.
    const bool controlledTX=controlled&&r&&r->stationConfigured&&r->txMapped;
    if(runtimeTXFailure){
        // A failed TX service can leave a known RX hang during cleanup.
        // Require the RX signature and a locally verified, stopped TX owner.
        if(!rxStuck||!r->txStopVerified||!r->stationConfigured||!r->txMapped)return false;
    }else if(mode!=PassiveStopMode::Quarantine&&
       ((!controlled&&!power)||cleanStopped||(txPending?!controlledTX:!rxStuck)))return false;
    if(!r||(!r->stationRequested&&!controlled&&!power)||!r->lease||r->retainedForSafety||_recoveryUncertain||
        !_devicePowerOn||_systemSleeping||_passivePowerBlocked||(!rxStuck&&!txPending&&!cleanStopped)||
        !r->engine.busMasterOff||!r->engine.interruptsOff||!_pci||!_powerMap||
        !_iqTimer||(_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U||_resetGeneration==UINT32_MAX)return false;
    uint32_t enabled=0,pending=0,disabled=0;
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    const bool stalledPCU=!r->engine.pcuIdle&&controlledTX&&rxStuck&&r->txStopVerified&&
        verifiedStalledPCUStop(bus,r->engine);
    if(!r->engine.pcuIdle&&!stalledPCU)return false;
    if(!E::read(bus,0x0840,enabled)||!T::pending(bus,pending,15)||!E::read(bus,0x0880,disabled)||
        (enabled&0x3ffU)||(txPending?(pending!=1||!(disabled&1U)):pending!=0))return false;
    const uint64_t now=integratedNowMs(this);
    if(!controlled&&!power){
        if(now<r->dmaResetWindowMs)return false;
        if(!r->dmaResetWindowMs||now-r->dmaResetWindowMs>=60000){r->dmaResetWindowMs=now;r->dmaResetBurst=0;}
        if(r->dmaResetBurst>=3)return false;
        ++r->dmaResetBurst;
    }else if(controlled){
        // Planned channel transitions already require a full reset. Keep them
        // separate from the three/minute runtime-fault budget: a bounded
        // 13-channel scan must not fail on its fourth legitimate transition.
        ++r->controlDMAResetAttempts;
    }else ++r->powerDMAResetAttempts;
    if(!controlled&&!power)invalidateExternalAssociation();
    ++r->dmaResetAttempts;
    r->txPendingReset=txPending;r->cleanResetRequested=cleanStopped;
    r->dmaResetReason=stalledPCU?"rx-dma-0x1c0-pcu-stalled":
        txPending?(rxStuck?"rx-0x1c0-and-tx-pending-after-quiet-abort":"tx-pending-after-quiet-abort"):
        rxStuck?"rx-dma-state-0x1c0":r->runtimeRecoveryReason;
    r->dmaResetLastTXEnabled=enabled;r->dmaResetLastTXPending=pending;
    r->dmaResetLastCommand=r->engine.stopCommand;r->dmaResetLastDMA=r->engine.stopDMAStatus;
    r->dmaResetProofCommand=r->dmaResetProofDMA=0xffffffffU;
    r->dmaResetProofTXEnabled=r->dmaResetProofTXPending=0xffffffffU;
    r->dmaResetProofVerified=false;
    if(r->interrupt)r->interrupt->disable();
    _iqTimer->cancelTimeout();
    r->active=false;r->retainedForSafety=true;r->status=txPending?"tx-dma-reset-in-progress":"rx-dma-reset-in-progress";
    r->station.disable();r->fragments.reset();r->reorder.reset();r->blockAck.reset();r->txBAProgressMask=0;r->txBAProgressPending=false;r->htRuntimeConfigured=false;if(r->security)r->security->reset();stationLinkUpdate();
    _iqIntegratedReport.asyncIQ.report.iqValid=false;_iqIntegratedReport.iqValid=false;
    _iqIntegratedReport.preparationPassed=false;
    setProperty("Ath9kStationSecurityStatus","resetting");
    r->stalledPCUResetAuthorized=stalledPCU;
    _resumeResetAuthorized=_dmaResetAuthorized=true;uint32_t raw=0;
    const bool proof=resetOperationalHardware(raw,true);
    _resumeResetAuthorized=_dmaResetAuthorized=false;
    r->stalledPCUResetAuthorized=false;
    r->txPendingReset=r->cleanResetRequested=false;
    if(proof){
        // Only a completed hardware reset AND post-reset RX/TX/PCU proof
        // can turn the retained mappings into reusable memory. BME stayed off.
        ++r->dmaResetQuiescences;
        if(controlled)++r->controlDMAResetProofs;
        if(power)++r->powerDMAResetProofs;
        r->dmaResetProofVerified=true;
        r->txStopVerified=true;
        discardStationTXBatch();
        r->engine.stopped=r->engine.dmaIdle=r->engine.pcuIdle=true;
        r->engine.failure=false;r->retainedForSafety=false;r->lease=false;
        (void)_hardwareLifecycle.stop();
        _integratedAsyncPending=false;_operationalRecoverable=true;
        if(mode==PassiveStopMode::ControlIdle||power){
            // Reset proof includes PHY_ACTIVE=0. A cancel/disconnect ends here:
            // no descriptor writes, new INI, IRQ enable or automatic RX restart.
            r->dmaResetRestartPending=false;r->engine.resetRequired=false;
            _resetReinitPending=false;_integratedRunning=false;
            _integratedPHYAuthorized=_integratedCalAuthorized=false;
            auto &a=_iqIntegratedReport;
            a.phyOffAttempted=a.phyOffConfirmed=true;a.stage=I::Stage::Complete;
            a.result=I::Result::PHYCalibrationCancelled;
            r->status=power?"power-suspend-reset-verified":"control-idle-reset-verified";
            setProperty("Ath9kRecoveryState","runtime-stopped-verified-reset-required");
            publishIntegratedINIReport(a);publishPassiveRX();return true;
        }
        r->dmaResetRestartPending=true;
        // Restart INI from a fresh timer callback: no deep reset/INI call
        // chain nested under descriptor drain or the IRQ workloop service.
        _integratedAsyncPending=false;_operationalRecoverable=true;
        _pendingResetSREV=raw;_resetReinitPending=true;
        r->status="rx-dma-reset-proven-awaiting-ini";
        setProperty("Ath9kRecoveryState","dma-reset-proven-awaiting-ini");
        _iqTimer->enable();
        if(_iqTimer->setTimeoutMS(20)==kIOReturnSuccess){publishPassiveRX();return true;}
        _resetReinitPending=false;
    }
    if(controlled)++r->controlDMAResetFailures;
    if(power)++r->powerDMAResetFailures;
    failDMAReset("rx-dma-reset-failed");
    return true; // Handled, including permanent quarantine on failure.
}

void Ath9kPCIDevice::failDMAReset(const char *reason){
    if(_passiveRX)_passiveRX->retainedForSafety=true;
    _resetReinitPending=false;_operationalRecoverable=false;_recoveryUncertain=true;
    _hardwareLifecycle.recoveryUncertain();stopPassiveRX(reason);
    setProperty("Ath9kIntegratedINIPowerCycleRequired",true);
    setProperty("Ath9kRecoveryState","dma-reset-failed-power-cycle-required");publishPassiveRX();
}

IOReturn Ath9kPCIDevice::resumePowerAction(OSObject *owner,void *,void *,void *,void *){
    auto *d=static_cast<Ath9kPCIDevice *>(owner);
    d->_systemSleeping=false;
    if(!d->_devicePowerOn||d->_serviceStopping)return kIOReturnNotReady;
    d->_passivePowerBlocked=false;
    if(d->_control){d->controlPowerResume();return kIOReturnSuccess;}
    return d->resumeOperationalRX()?kIOReturnSuccess:kIOReturnNotReady;
}
