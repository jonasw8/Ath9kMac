#include "Ath9kRuntime.hpp"

bool Ath9kPCIDevice::passiveRXPrepared() const {
    return _passiveRX && _passiveRX->mapped && _passiveRX->attached &&
        _passiveRX->pciQuiescedForINI && (!_passiveRX->stationRequested || _passiveRX->txMapped);
}

bool Ath9kPCIDevice::passiveRXActive() const {
    return _passiveRX && _passiveRX->active;
}

bool Ath9kPCIDevice::preparePassiveRX()
{
    if (getProperty("Ath9kExperimentalAR9287PassiveRX")!=kOSBooleanTrue) return false;
    if (_passiveRX) return passiveRXPrepared();
    if (!_pci || !_iqWorkLoop || !_iqTimer) return false;
    if(!_passivePowerNotifier)_passivePowerNotifier=registerPrioritySleepWakeInterest(
        &Ath9kPCIDevice::passivePowerNotice,this,nullptr);
    if (!_passivePowerNotifier) {
        setProperty("Ath9kPassiveRXStatus","power-notifier-unavailable");return false;
    }
    auto *r=new R();
    if (!r) {setProperty("Ath9kPassiveRXStatus","resource-allocation-failed");return false;}
    _passiveRX=r;r->status="dma-allocation-failed";
    r->engine=E::State();
    r->continuous=getProperty("Ath9kExperimentalAR9287ContinuousRX")==kOSBooleanTrue;
    r->station=W::State();r->fragments.reset();
    r->beaconRSSI=-128;r->ani=Ath9k::AR9002ANI::State();
    r->stationRequested=getProperty("Ath9kExperimentalAR9287Station")==kOSBooleanTrue;
    if(r->stationRequested)r->continuous=true;
    r->memory=IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task,kIODirectionInOut,R::totalBytes,4096);
    if (!r->memory) {publishPassiveRX();return false;}
    r->bytes=static_cast<uint8_t *>(r->memory->getBytesNoCopy());
    if (!r->bytes) {publishPassiveRX();return false;}
    bzero(r->bytes,R::totalBytes);
    if (r->memory->prepare()!=kIOReturnSuccess) {
        r->status="dma-memory-prepare-failed";publishPassiveRX();return false;
    }
    r->memoryPrepared=true;
    // Device mapper is essential with AppleVTD. CPU virtual/physical addresses
    // are never used as PCI bus addresses. 32-bit IOVM output is mandatory.
    r->mapper=IOMapper::copyMapperForDevice(_pci);
    r->command=IODMACommand::withSpecification(kIODMACommandOutputHost32,32,4096,
        IODMACommand::kMapped,0,4,r->mapper);
    if (!r->command || r->command->setMemoryDescriptor(r->memory,false)!=kIOReturnSuccess ||
        r->command->prepare()!=kIOReturnSuccess) {
        r->status="dma-command-prepare-failed";publishPassiveRX();return false;
    }
    r->commandPrepared=true;
    // 128-byte descriptor slots never cross a 4-KiB page. Buffers are 2 KiB.
    // Each span must be a single mapped segment; the allocation itself may
    // be scattered. This avoids a large physically-contiguous allocation.
    for (size_t i=0;i<R::count;++i) {
        for (unsigned part=0;part<2;++part) {
            UInt64 offset=part ? R::descriptorBytes+i*R::bufferStride : i*R::stride;
            const UInt64 length=part ? R::bufferSize : sizeof(r->images[i]);
            IODMACommand::Segment32 seg={};UInt32 count=1;
            if (r->command->gen32IOVMSegments(&offset,&seg,&count)!=kIOReturnSuccess ||
                count!=1 || !seg.fIOVMAddr || (seg.fIOVMAddr&3U) ||
                seg.fLength<length || uint64_t(seg.fIOVMAddr)+length>(1ULL<<32)) {
                r->status="dma32-span-not-contiguous";publishPassiveRX();return false;
            }
            if (part) r->bufferDMA[i]=seg.fIOVMAddr;
            else r->descriptorDMA[i]=seg.fIOVMAddr;
        }
    }
    if (Ath9k::AR9002LegacyRX::setup(r->images,R::count,r->descriptorDMA,r->bufferDMA,
            R::bufferSize)!=Ath9k::AR9002LegacyRX::RingResult::OK) {
        r->status="dma32-ring-invalid";publishPassiveRX();return false;
    }
    for (size_t i=0;i<R::count;++i) memcpy(r->descriptor(i),&r->images[i],sizeof(r->images[i]));
    // Single CPU->device sync before ownership transfer. This finite chain
    // is never recycled or overwritten while the engine owns its memory.
    if (r->command->synchronize(kIODirectionOut)!=kIOReturnSuccess) {
        r->status="dma-initial-sync-failed";publishPassiveRX();return false;
    }
    OSSynchronizeIO();r->mapped=true;
    setProperty("Ath9kLegacyRXDMAHardwareMapped",true);
    // Prefer an OS-routed MSI vector; otherwise use the level interrupt.
    int selected=-1,fallback=-1;
    for (int i=0;i<16;++i) {
        int type=0;if (_pci->getInterruptType(i,&type)!=kIOReturnSuccess) break;
        if ((type&kIOInterruptTypePCIMessaged)&&(!_chip||_chip->pcie)) {selected=i;r->msi=true;break;}
        if (type&kIOInterruptTypeLevel) fallback=i;
    }
    if (selected<0) selected=fallback;
    if (selected<0) {r->status="supported-pci-interrupt-unavailable";publishPassiveRX();return false;}
    if (r->msi) {
        UInt8 cap=0;
        if (!_pci->findPCICapability(kIOPCIMSICapability,&cap) || !cap) {
            r->status="msi-capability-unavailable";publishPassiveRX();return false;
        }
        r->msi64=(_pci->configRead16(cap+2)&0x80U)!=0;
    }
    r->interruptIndex=selected;
    r->pciBeforeIRQ=_pci->configRead16(kIOPCIConfigCommand);
    uint32_t rx=0,tx=0;
    if (!_powerMap || (r->pciBeforeIRQ&6U)!=2U ||
        !Ath9k::Ath9kKernelMMIO::read32(_powerMap,0x0008,&rx) ||
        !Ath9k::Ath9kKernelMMIO::read32(_powerMap,0x0840,&tx) ||
        Ath9k::AR9002RXPreflight::suspicious(rx) || Ath9k::AR9002RXPreflight::suspicious(tx) ||
        (rx&Ath9k::AR9002LegacyRX::kRXEnable) || (tx&0x3ffU)) {
        (void)passiveBusMaster(this,false);
        r->retainedForSafety=true;
        _recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();
        setProperty("Ath9kRecoveryState","pre-irq-pci-state-power-cycle-required");
        setProperty("Ath9kIntegratedINIPowerCycleRequired",true);
        r->status="pci-or-dma-not-idle-before-irq";publishPassiveRX();return false;
    }
    // Apple IOPCIMessagedInterruptController::registerInterrupt calls
    // enableDeviceMSI(), which sets PCI Command BME even with the vector
    // disabled. No RXDP/RXE/TX queue has been armed at this point.
    r->irqRegistrationAttempted=true;
    r->interrupt=IOInterruptEventSource::interruptEventSource(this,
        &Ath9kPCIDevice::passiveRXInterrupt,_pci,selected);
    if (r->interrupt) r->interrupt->disable();
    const bool attached=r->interrupt &&
        _iqWorkLoop->addEventSource(r->interrupt)==kIOReturnSuccess;
    r->attached=attached;
    // Re-establish and verify memory-only PCI ownership on ALL registration
    // outcomes, before entering the INI transport's strict BME-off gate.
    if (!quiescePassiveRXAfterIRQ()) {publishPassiveRX();return false;}
    if (!attached) {
        r->status="interrupt-attach-failed";publishPassiveRX();return false;
    }
    if(r->stationRequested&&!prepareStationTX()) {
        publishPassiveRX();return false;
    }
    r->status="resources-prepared-pci-memory-only";publishPassiveRX();return true;
}

bool Ath9kPCIDevice::quiescePassiveRXAfterIRQ()
{
    auto *r=_passiveRX;
    if (!r || !r->irqRegistrationAttempted || r->attempted || r->active || !_pci)
        return false;
    r->pciAfterIRQ=_pci->configRead16(kIOPCIConfigCommand);
    const bool off=passiveBusMaster(this,false);
    r->pciAfterQuiesce=_pci->configRead16(kIOPCIConfigCommand);
    uint32_t rx=0,tx=0;
    const bool idle=_powerMap &&
        Ath9k::Ath9kKernelMMIO::read32(_powerMap,0x0008,&rx) &&
        Ath9k::Ath9kKernelMMIO::read32(_powerMap,0x0840,&tx) &&
        !Ath9k::AR9002RXPreflight::suspicious(rx) &&
        !Ath9k::AR9002RXPreflight::suspicious(tx) &&
        !(rx&Ath9k::AR9002LegacyRX::kRXEnable) && !(tx&0x3ffU);
    r->pciQuiescedForINI=off && (r->pciAfterQuiesce&6U)==2U && idle;
    if (!r->pciQuiescedForINI) {
        r->status=off?"dma-not-idle-after-irq":"pci-bme-disable-failed-after-irq";
        r->retainedForSafety=true;
        _recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();
        setProperty("Ath9kRecoveryState","irq-registration-power-cycle-required");
        setProperty("Ath9kIntegratedINIPowerCycleRequired",true);
    }
    IOLog("Ath9kMac: IRQ registration PCI Command before=%04x after=%04x quiesced=%04x verified=%s\n",
        r->pciBeforeIRQ,r->pciAfterIRQ,r->pciAfterQuiesce,r->pciQuiescedForINI?"yes":"no");
    return r->pciQuiescedForINI;
}

bool Ath9kPCIDevice::passiveRead32(void *ctx,uint32_t off,uint32_t *v) {
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);
    return d && d->_devicePowerOn && d->_pci && d->_powerMap && d->_passiveRX && d->_passiveRX->lease &&
        (d->_pci->configRead16(kIOPCIConfigCommand)&2U) &&
        d->wakeStationRadio()&&Ath9k::Ath9kKernelMMIO::read32(d->_powerMap,off,v);
}

bool Ath9kPCIDevice::passiveWrite32(void *ctx,uint32_t off,uint32_t v) {
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);
    if (!d || !d->_devicePowerOn || !d->_pci || !d->_powerMap || !d->_passiveRX || !d->_passiveRX->lease ||
        !(d->_pci->configRead16(kIOPCIConfigCommand)&2U) ||
        (!E::writable(off) && !(d->_passiveRX->stationConfigured&&(off==0x0084||off==0x0088)))) return false;
    if(!d->wakeStationRadio())return false;
    // No TX queue/control addresses are in this whitelist. Never permit
    // enabling auto ACK/CTS, even if the portable transaction regresses.
    if (off==0x8048 && (v&E::kNoACKCTS)!=E::kNoACKCTS &&
        !d->_passiveRX->stationConfigured) return false;
    if ((off==0x0084 || off==0x0088) && d->_passiveRX->stationConfigured)
        return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,v);
    if (off==0x0008 && v!=Ath9k::AR9002LegacyRX::kRXEnable &&
        v!=Ath9k::AR9002LegacyRX::kRXDisable) return false;
    return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,v);
}

bool Ath9kPCIDevice::passiveBusMaster(void *ctx,bool on) {
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);
    if (!d || !d->_pci) return false;
    if (on && (!d->_passiveRX || !d->_passiveRX->lease || !d->passiveRXPrepared() ||
        d->_recoveryUncertain || d->_passivePowerBlocked || !d->_integratedRunning)) return false;
    d->_pci->setBusMasterEnable(on);
    const UInt16 command=d->_pci->configRead16(kIOPCIConfigCommand);
    const bool enabled=(command&4U)!=0;
    d->setProperty("Ath9kDMABusMasterEnabled",enabled);
    d->setProperty("Ath9kPCIBusMasterEnabled",enabled);
    return command!=0xffffU && (command&2U) && enabled==on;
}

bool Ath9kPCIDevice::passiveCalWrite32(void *ctx,uint32_t off,uint32_t v) {
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);
    if (!d || !d->passiveRXActive() || !d->_integratedCalAuthorized ||
        !d->_pci) return false;
    const UInt16 command=d->_pci->configRead16(kIOPCIConfigCommand);
    const bool live=(command&6U)==6U;
    const bool paused=(command&6U)==2U && d->_passiveRX->engine.stopped &&
        d->_passiveRX->engine.interruptsOff && d->_passiveRX->lease;
    if ((!live && !paused)||!d->wakeStationRadio()) return false;
    // The same RX lease permits IQ cleanup after a verified pause if a
    // rearm fails. The original INI transport still refuses live BME.
    if (off!=C::kCalMode && off!=C::kTiming4 && off!=C::kTiming4+C::kTiming4ChainStride &&
        !(d->_iqIntegratedReport.asyncIQ.ht40&&d->_passiveRX->adcDC.pending&&(off==0x99b4||off==0xa9b4)))
        return false;
    return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,v);
}

bool Ath9kPCIDevice::passiveNFWrite32(void *ctx,uint32_t off,uint32_t v) {
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);
    if (!d || !d->_passiveRX || !d->_passiveRX->lease || !d->_integratedCalAuthorized ||
        !d->_pci || d->_recoveryUncertain || d->_passivePowerBlocked) return false;
    const auto *r=d->_passiveRX;const auto command=d->_pci->configRead16(kIOPCIConfigCommand)&6U;
    const bool paused=command==2U&&r->engine.stopped&&r->engine.interruptsOff;
    const bool live=command==6U&&r->active&&r->stationConfigured&&r->engine.running&&
        !r->engine.failure&&!d->_iqIntegratedReport.asyncIQ.pending;
    if(!paused&&!live)return false;
    const uint32_t allowed=off==N::kAGC?(N::kNF|N::kEnableNF|N::kNoUpdateNF):
        ((off==N::kCCA0 || off==N::kCCA1 || (d->_iqIntegratedReport.asyncIQ.ht40&&(off==0x99bc||off==0xa9bc)))?0x1ffU:0U);
    uint32_t before=0;
    if (!allowed || !passiveRead32(ctx,off,&before) ||
        Ath9k::AR9002RXPreflight::suspicious(before) || ((before^v)&~allowed)) return false;
    return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,v);
}

bool Ath9kPCIDevice::startPassiveRX()
{
    auto *r=_passiveRX;
    if (!passiveRXPrepared() || r->attempted || !_iqIntegratedReport.preRXPreparationPassed ||
        _iqIntegratedReport.phyOffAttempted || _recoveryUncertain || _passivePowerBlocked) return false;
    r->attempted=true;r->lease=true;r->status="starting";
    r->streaming=(r->stationRequested||(_control&&_control->owned))&&r->continuous;
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    Ath9k::AR9002PassiveRXGate::Conditions p;
    const auto &a=_iqIntegratedReport;
    p.eepromValidated=_boardCalibrationValid;p.boardValuesApplied=a.digitalBoardWrites==16;
    p.olcApplied=a.analogWrites==(a.closedLoopPower?3U:4U)&&a.powerApplied;p.channelProgrammed=a.rfChannelPrepared;
    p.powerCalibrationApplied=a.powerApplied;p.txPermanentlyInhibited=true;
    p.initialAGCAndNFComplete=a.preRXPreparationPassed;
    p.iqDeferredUntilRX=a.asyncIQ.report.iqDeferredUntilRX;p.phyActive=a.phyActiveConfirmed;
    p.ringDMA32Mapped=r->mapped;p.interruptHandlerReady=r->attached;
    uint32_t cmd=0,obs=0,dbg=0;
    p.dmaStopCanBeVerified=E::read(bus,0x0008,cmd)&&E::read(bus,0x806c,obs)&&E::read(bus,0x00fc,dbg)&&
        !(cmd&Ath9k::AR9002LegacyRX::kRXEnable)&&!(obs&0x01f00000U)&&
        (_pci->configRead16(kIOPCIConfigCommand)&6U)==2U;
    setProperty("Ath9kPassiveRXStartGate",Ath9k::AR9002PassiveRXGate::name(
        Ath9k::AR9002PassiveRXGate::evaluate(p)));
    r->interrupt->enable();
    if (!E::start(bus,p,r->descriptorDMA[0],r->msi,r->msi64,r->engine)) {
        stopPassiveRX("rx-start-failed");return false;
    }
    r->active=true;r->startedMs=integratedNowMs(this);r->publishedMs=r->lastServiceMs=r->startedMs;
    r->rxLastProgressMs=r->startedMs;r->rxEvidenceMs=r->rxStallSinceMs=0;r->rxStallSamples=0;
    (void)_hardwareLifecycle.receive(a.preRXPreparationPassed,a.phyActiveConfirmed,r->mapped,r->attached);
    if (r->startedMs>UINT64_MAX-2*R::calibrationIntervalMs) {
        stopPassiveRX("rx-monotonic-clock-failure");return false;
    }
    r->nextNFMs=r->startedMs+R::calibrationIntervalMs;
    r->status=r->continuous?"continuous-beacon-rx":"capturing-beacons";
    setProperty("Ath9kRecoveryState","passive-rx-capture-in-progress");
    if(r->dmaResetRestartPending){++r->dmaResetRestarts;r->dmaResetRestartPending=false;}
    publishPassiveRX();
    if (_iqTimer->setTimeoutMS(20)!=kIOReturnSuccess) {
        stopPassiveRX("rx-timer-scheduling-failed");return false;
    }
    return true;
}

void Ath9kPCIDevice::passiveRXInterrupt(OSObject *owner,IOInterruptEventSource *,int count) {
    auto *d=OSDynamicCast(Ath9kPCIDevice,owner);
    if (d && d->_passiveRX && d->_passiveRX->active) {
        if (count>0) d->_passiveRX->irqEvents+=static_cast<uint32_t>(count);
        d->servicePassiveRX(true);
    }
}

void Ath9kPCIDevice::servicePassiveRX(bool fromInterrupt)
{
    auto *r=_passiveRX;if (!r || !r->active) return;
    struct IdleRadio {Ath9kPCIDevice *device;~IdleRadio(){device->sleepStationRadio();}} idleRadio{this};
    if(!wakeStationRadio()){E::fail(r->engine,r->stationPowerFailedOffset,"station-power-wake-failed");stopPassiveRX("station-power-wake-failed");return;}
    WorkDuration duration{workClockUs(),r->serviceMaxUs,&r->serviceTotalUs,&r->serviceCalls};
    if(r->engine.failure){stopPassiveRX("runtime-transaction-failed");return;}
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    if (fromInterrupt) ++r->irqCalls;else ++r->polls;
    if (fromInterrupt && r->pollingFallback) {++r->irqSpurious;return;}
    bool ours=false;
    if (!E::claimAndMask(bus,r->engine,ours,r->pollingFallback)) {
        stopPassiveRX("pci-or-irq-access-failed");return;
    }
    if (fromInterrupt && !ours) {
        ++r->irqSpurious;++r->irqUnclaimedStreak;
        // A concrete guard for the unclaimed IRQ storm observed on 0.0.45.
        // Keep RX/DMA running with masked IRQs and bounded watchdog polling;
        // never label frames drained by the timer as IRQ-owned traffic.
        if (r->irqUnclaimedStreak>=R::unclaimedIRQBudget) {
            r->interrupt->disable();
            if (!E::mask(bus,r->engine)) {stopPassiveRX("irq-fallback-mask-failed");return;}
            r->pollingFallback=true;r->status=r->continuous?"continuous-beacon-rx-polling-fallback":
                "capturing-beacons-polling-fallback";
            publishPassiveRX();
        }
        return; // No DMA sync, calibration poll or MSI rearm for a spurious callback.
    }
    if (fromInterrupt && ours) {
        ++r->irqOwned;r->irqUnclaimedStreak=0;r->irqObservedISR|=r->engine.lastISR;
    }
    r->eol=r->eol || (r->engine.lastISR&0x10U);
    if (!r->streaming&&r->command->synchronize(kIODirectionIn)!=kIOReturnSuccess) {
        stopPassiveRX("dma-cpu-sync-failed");return;
    }
    OSSynchronizeIO();
    const uint64_t consumedBefore=r->consumed;
    const bool continuation=!fromInterrupt&&r->rxBudgetPending;
    const uint64_t drainStarted=integratedNowMs(this);
    if(drainStarted<r->lastServiceMs||drainStarted>UINT64_MAX-R::rxServiceBudgetMs){
        stopPassiveRX("rx-monotonic-clock-failure");return;
    }
    drainPassiveRX(continuation&&r->streaming?R::rxContinuationBudget:R::rxNormalBudget,
        r->streaming?drainStarted+R::rxServiceBudgetMs:0);
    if (fromInterrupt) r->irqDescriptors+=r->consumed-consumedBefore;
    else {
        const auto frames=r->consumed-consumedBefore;r->watchdogDescriptors+=frames;
        if(continuation)r->timerContinuationDescriptors+=frames;else r->timerWatchdogDescriptors+=frames;
    }
    if(!r->active)return; // A nested TX timeout may have transferred ownership to reset/INI.
    if(r->engine.failure){stopPassiveRX("rx-descriptor-transfer-failed");return;}
    if(r->nativeKeyPending){
        if(!recyclePassiveRX(false))return;
    }
    r->rxBudgetPending=nextPassiveRXDone();
    if(r->rxBudgetPending)++r->rxBudgetDeferrals;
    if(r->engine.failure){stopPassiveRX("rx-descriptor-peek-failed");return;}
    const uint64_t now=integratedNowMs(this);
    if (now<r->lastServiceMs || now>UINT64_MAX-2*R::calibrationIntervalMs) {
        stopPassiveRX("rx-monotonic-clock-failure");return;
    }
    r->lastServiceMs=now;r->elapsedMs=now-r->startedMs;
    if(r->station.htActive){r->reorder.expire(now,this,deliverOrderedStationData);
        if(_networkSink.flush)_networkSink.flush(_networkSink.context);}
    if(!serviceStationTX(now,false,fromInterrupt?1U:2U)){
        if(r->active)stopPassiveRX("station-tx-service-failed",PassiveStopMode::RuntimeTXFailure);
        return;
    }
    if(!watchRXProgress(now,r->consumed!=consumedBefore,!fromInterrupt))return;
    if (r->engine.lastISR&0x20U) {
        ++r->fifoOverruns;
        // EOL/RXORN may arrive together after the finite bank runs out. A
        // verified TX+RX stop, stopped-bank drain and restart can recover
        // this without discarding the association or WPA2 replay/key state.
        // recyclePassiveRX retains/quarantines on ANY unverified DMA access.
        if(r->streaming){
            if(!kickPassiveRX()){stopPassiveRX("rx-stream-overrun-rearm-failed");return;}
            ++r->fifoRearms;
        }else if(r->continuous){
            if(!recyclePassiveRX(false))return;
            ++r->fifoRearms;
        }else{
            stopPassiveRX("rx-fifo-overrun");return;
        }
    }else if(!r->streaming&&r->continuous&&(r->cursor>=R::recycleAt||(r->engine.lastISR&0x10U))){
        const bool early=r->cursor<R::count&&!(r->engine.lastISR&0x10U);
        if(!recyclePassiveRX(false))return;
        if(early)++r->earlyBankRecycles;
    }
    if(r->streaming&&(r->engine.lastISR&0x10U)&&!kickPassiveRX()){
        stopPassiveRX("rx-stream-eol-rearm-failed");return;
    }
    if (!maintainPassiveRX(now,!fromInterrupt)) return;
    if(!fromInterrupt&&r->stationConfigured){
        const E::Bus ab{this,passiveRead32,aniWrite32,passiveBusMaster,powerDelay};
        const auto ar=Ath9k::AR9002ANI::monitor(ab,r->ani,now,_iqIntegratedReport.macClockMHz,r->beaconRSSI);
        if(ar==Ath9k::AR9002ANI::Result::ReadFailure||ar==Ath9k::AR9002ANI::Result::WriteFailure){
            _iqIntegratedReport.failureValid=true;_iqIntegratedReport.failedOffset=r->ani.failedOffset;
            stopPassiveRX("ani-access-failed");return;
        }
    }
    if(r->stationRequested && !r->stationConfigured && _iqIntegratedReport.iqValid){
        if(r->streaming){
            if(!configureStationTX()){stopPassiveRX("station-live-configure-failed");return;}
        }else if(!recyclePassiveRX(false))return;
    }
    auto &a=_iqIntegratedReport;
    a.preparationPassed=a.preRXPreparationPassed && a.iqValid && !a.failureValid && !a.cleanupFailed;
    if (!r->streaming&&(r->cursor==R::count || (r->engine.lastISR&0x10U))) {
        if (!r->continuous) {
            if (r->cursor==R::count) {stopPassiveRX("descriptor-bank-complete");return;}
        } else if (!recyclePassiveRX(false)) return;
    }
    if(r->streaming&&!applyTemperatureCompensation()){
        stopPassiveRX("temperature-compensation-failed");return;
    }
    // Do not submit a new frame immediately before stopping the bank.
    if(!serviceStationTX(now,true,fromInterrupt?1U:2U)){
        if(r->active)stopPassiveRX("station-tx-submit-failed",PassiveStopMode::RuntimeTXFailure);
        return;
    }
    if (!r->continuous && r->elapsedMs>=32000) {
        stopPassiveRX(r->beacons?"capture-time-limit":"capture-time-limit-no-beacons");return;
    }
    if (now-r->publishedMs>=1000) {
        if(r->throughputAtMs&&now>r->throughputAtMs){
            const auto elapsed=now-r->throughputAtMs;
            r->rxBitsPerSecond=(r->ethernetRXBytes-r->throughputRXBytes)*8000U/elapsed;
            r->txBitsPerSecond=(r->ethernetTXBytes-r->throughputTXBytes)*8000U/elapsed;
        }
        r->throughputAtMs=now;r->throughputRXBytes=r->ethernetRXBytes;r->throughputTXBytes=r->ethernetTXBytes;
        r->publishedMs=now;publishIntegratedINIReport(a);publishPassiveRX();
    }
    bool rearm=ours;
    if (!r->pollingFallback && !fromInterrupt && r->msi && !rearm) {
        uint32_t msi=0;
        if (!E::read(bus,E::kMSI,msi,r->engine)) {stopPassiveRX("irq-msi-read-failed");return;}
        rearm=(msi&1U)==0;
    }
    if (!r->pollingFallback && rearm && !E::enable(bus,r->engine)) {
        stopPassiveRX("irq-rearm-failed");return;
    }
    if ((!fromInterrupt || r->rxBudgetPending) &&
        _iqTimer->setTimeoutMS(r->rxBudgetPending?1:20)!=kIOReturnSuccess)
        stopPassiveRX("rx-timer-scheduling-failed");
}

void Ath9kPCIDevice::drainPassiveRX(unsigned budget,uint64_t deadlineMs)
{
    auto *r=_passiveRX;
    if(!r)return;
    WorkDuration duration{workClockUs(),r->rxDrainMaxUs};
    struct FlushGuard {Ath9kNetworkSink &sink;~FlushGuard(){if(sink.flush)sink.flush(sink.context);}} flushGuard{_networkSink};
    // Streaming reads the DMA command's actual backing (including bounce
    // buffers). A whole-map sync-out would overwrite live device-owned RX.
    for (unsigned n=0;n<budget && r->active && r->cursor<R::count;++n) {
        if(n&&deadlineMs&&integratedNowMs(this)>=deadlineMs)break;
        const uint32_t index=r->cursor;
        if(r->streaming&&index==r->heldDescriptor)break;
        const auto *desc=r->descriptor(index);
        if(r->streaming){
            if(!readRXDescriptor(index,r->streamSnapshot))return;
            desc=&r->streamSnapshot;
        }
        S::FrameStatus f;
        auto result=S::decode(desc,true,R::bufferSize,f);
        bool lost=false;
        if(result==S::Result::InProgress){
            const uint32_t next=r->streaming?(index+1)%R::count:index+1;
            if(next>=R::count||next==r->heldDescriptor||!desc->link)break;
            if(desc->link!=r->descriptorDMA[next]){
                E::fail(r->engine,0x000c,"descriptor-lookahead-link");return;
            }
            ++r->rxLookaheads;
            Ath9k::AR9002LegacyRX::DMADescriptor successor;S::FrameStatus after;
            if(!readRXDescriptor(next,successor))return;
            const auto nextResult=S::decode(&successor,true,R::bufferSize,after);
            if(nextResult==S::Result::InProgress)break;
            if(nextResult==S::Result::CorruptDescriptor){
                ++r->corruptDescriptors;E::fail(r->engine,0x000c,"descriptor-lookahead-poison");return;
            }
            // The successor has completed. Re-read the current descriptor:
            // a late DONE must not be mistaken for corruption (Linux recv.c).
            if(!readRXDescriptor(index,r->streamSnapshot))return;
            desc=&r->streamSnapshot;result=S::decode(desc,true,R::bufferSize,f);
            if(result==S::Result::InProgress){
                lost=true;++r->rxLostDONE;r->rxDiscardUntilEnd=true;
            }else ++r->rxLateDONE;
        }
        const bool more=(desc->hw[1]&0x1000U)!=0;
        const bool continuing=r->rxDiscardUntilEnd;
        const bool discard=lost||continuing||more;
        if(!lost&&(continuing||more))r->rxDiscardUntilEnd=more;
        if(more&&!continuing&&!lost)++r->lengthErrors;
        const uint8_t *bytes=r->buffer(index);
        if(r->streaming){
            if(result==S::Result::CorruptDescriptor){
                ++r->corruptDescriptors;E::fail(r->engine,0x000c,"descriptor-poison");return;
            }
            const size_t length=f.length<R::bufferSize?f.length:R::bufferSize;
            // Observe DONE first, then copy payload while this descriptor
            // remains withheld from hardware. Keep a separate QoS scratch.
            if(!discard&&length&&r->command->readBytes(R::descriptorBytes+index*R::bufferStride,r->streamFrame,length)!=length){
                E::fail(r->engine,0x000c,"rx-buffer-read-short");return;
            }
            OSSynchronizeIO();bytes=r->streamFrame;
            if(r->engine.running&&!replenishPassiveRX(index))return;
        }
        r->cursor=r->streaming?(index+1)%R::count:index+1;++r->consumed;
        if(discard){
            // Discard the damaged descriptor and every possible continuation
            // through the first non-MORE successor. No payload or PN accepted.
            ++r->errors;++r->rxSequenceDrops;r->fragments.reset();continue;
        }
        // With key search disabled, ciphertext may carry DECRYPT_CRC_ERR.
        // Retain only CRC/PHY-clean ciphertext for independent CCMP MIC/PN
        // verification; never deliver it based on this exception alone.
        if(result==S::Result::FCSOrPHYError && r->security && f.length>=48 &&
            f.length<=R::bufferSize && f.rate<0x90U && (f.flags&(S::kDecryptCRCError|S::kKeyMiss)) &&
            !(f.flags&(S::kCRCError|S::kPHYError|S::kMICError)) && (bytes[1]&0x40U)) {
            ++r->decryptErrors;result=S::Result::Ready;
        }
        if (result!=S::Result::Ready) {
            ++r->errors;
            if (result==S::Result::FCSOrPHYError) {
                if (f.flags&S::kCRCError) ++r->crcErrors;
                if (f.flags&S::kPHYError) ++r->phyErrors;
                if (f.flags&S::kDecryptCRCError) ++r->decryptErrors;
                if (f.flags&S::kMICError) ++r->micErrors;
                if (!(f.flags&S::kFrameOK) && !(f.flags&S::kErrorMask)) ++r->frameNotOK;
            } else if (result==S::Result::TruncatedOrChained) ++r->lengthErrors;
            else if (result==S::Result::CorruptDescriptor) ++r->corruptDescriptors;
            else ++r->otherErrors;
            continue;
        }
        ++r->validFrames;
        ++r->rateCounts[f.rate];
        const auto *visit=_advanced?_advanced->background:nullptr;
        if((visit&&visit->detached)||(_control&&_control->disconnectTXPending)){
            // The station's keys belong to the home snapshot. Only BSS
            // discovery is valid until that association is restored.
            if(f.length<40)continue;
            const unsigned subtype=bytes[0]&0xfcU;
            if(subtype==0x50&&W::equal(bytes+4,_macAddress,6))
                controlObserve(bytes,f.length-4,f.rssiValid?f.rssi:-128,integratedNowMs(this));
            if(subtype!=0x80)continue;
        }else if(r->stationRequested && f.length>=4){
            const size_t length=f.length-4;
            if(f.aggregate){
                ++r->htRXSubframes;r->htRXAggregateDMABytes+=f.length;
                if(!f.moreAggregate)++r->htRXAggregates;
            }
            if(length>=20&&(bytes[0]&0xfcU)==0x84U){(void)receiveHTControl(bytes,length);continue;}
            if(length>=36&&(bytes[0]&0xfcU)==0x50U){
                if(W::equal(bytes+4,_macAddress,6))controlObserve(bytes,length,f.rssiValid?f.rssi:-128,integratedNowMs(this));
            }
            if(length>=24 && (bytes[0]&0xfcU)!=0x80U){
                if((bytes[0]&0x0cU)==0) {
                    Ath9k::RXReorder::CryptoTag tag;tag.epoch=r->cryptoEpoch;tag.index=f.keyIndex;
                    tag.decrypted=r->engine.hardwareDecrypt&&f.keyIndexValid&&!f.keyMiss&&!(f.flags&S::kErrorMask);
                    if(advancedManagement(bytes,length,&tag))continue;
                    if(bytes[0]==0xd0&&controlSwitchAction(bytes,length,false))continue;
                    if((bytes[0]&0xfcU)==0xd0U)(void)receiveHTManagement(bytes,length);
                    else (void)r->station.managementFrame(bytes,length,integratedNowMs(this));
                    stationLinkUpdate();
                } else if((bytes[0]&0x0cU)==8) {
                    Ath9k::RXReorder::CryptoTag tag;tag.epoch=r->cryptoEpoch;tag.index=f.keyIndex;
                    tag.decrypted=r->engine.hardwareDecrypt&&f.keyIndexValid&&!f.keyMiss&&!(f.flags&S::kErrorMask);
                    tag.phyRateKbps=Ath9k::HT20::frameRateKbps(f.rate,f.shortGI,f.wide);
                    (void)receiveStationData(bytes,length,true,&tag);
                }
                continue;
            }
            if(r->station.beacon(bytes,length,integratedNowMs(this))){
                if(f.rssiValid)r->beaconRSSI=f.rssi;
                if(r->powerSave.enabled)(void)Ath9k::PowerSave::observe(bytes,length,r->station.aid,
                    _iqIntegratedReport.channelFrequencyMHz,_resetGeneration,integratedNowMs(this),r->powerSave.beacon);
            }
        }
        Ath9k::BeaconParser::Beacon beacon;
        if (f.length<40 || Ath9k::BeaconParser::parse(bytes,f.length-4,beacon)!=
                Ath9k::BeaconParser::Result::Complete) {
            if(_control&&_control->coverage.running&&f.length>=5&&(bytes[0]&0xfcU)==0x80U)
                ++_control->coverage.malformed;
            ++r->malformed;continue;
        }
        controlObserve(bytes,f.length-4,f.rssiValid?f.rssi:-128,integratedNowMs(this));
        ++r->beacons;
        size_t b=0;
        for (;b<r->bssCount;++b) if (!memcmp(r->bss[b].beacon.bssid,beacon.bssid,6)) break;
        if (b==r->bssCount) {
            if (b==R::maximumBSS) {++r->bssOverflow;continue;}
            ++r->bssCount;
        }
        auto &entry=r->bss[b];entry.beacon=beacon;entry.rssi=f.rssi;
        entry.rssiValid=f.rssiValid;++entry.seen;
        entry.frequencyMHz=_iqIntegratedReport.channelFrequencyMHz;
        entry.generation=_resetGeneration;entry.lastSeenMs=integratedNowMs(this);
    }
}

bool Ath9kPCIDevice::readRXDescriptor(uint32_t index,Ath9k::AR9002LegacyRX::DMADescriptor &out){
    auto *r=_passiveRX;
    if(!r||!r->command||!r->lease||index>=R::count)return false;
    const uint64_t offset=index*R::stride;
    const uint64_t statusOffset=offset+offsetof(Ath9k::AR9002LegacyRX::DMADescriptor,hw)+8*sizeof(uint32_t);
    for(unsigned attempt=0;attempt<R::rxSnapshotAttempts;++attempt){
        uint32_t done=0;
        if(r->command->readBytes(statusOffset,&done,sizeof(done))!=sizeof(done)){
            E::fail(r->engine,0x000c,"descriptor-status-read-short");return false;
        }
        if(Ath9k::AR9002RXPreflight::suspicious(done)){
            E::fail(r->engine,0x000c,"descriptor-status-poison",done,true);return false;
        }
        out={};
        if(!(done&S::kDone)){
            // No device-written header/status is owned yet. Read only the
            // software link; the existing successor/lost-DONE rules decide
            // whether it is safe to advance, including after a retry.
            if(r->command->readBytes(offset,&out.link,sizeof(out.link))!=sizeof(out.link)){
                E::fail(r->engine,0x000c,"descriptor-link-read-short");return false;
            }
            if(attempt){++r->rxSnapshotDeferred;r->rxSnapshotLastAttempts=attempt+1;}
            return true;
        }
        OSSynchronizeIO();
        if(r->command->readBytes(offset,&out,sizeof(out))!=sizeof(out)){
            E::fail(r->engine,0x000c,"descriptor-read-short");return false;
        }
        OSSynchronizeIO();
        if(Ath9k::AR9002RXPreflight::suspicious(out.hw[8])){
            E::fail(r->engine,0x000c,"descriptor-status-poison",out.hw[8],true);return false;
        }
        if(out.hw[8]&S::kDone){
            if(attempt){++r->rxSnapshotRecovered;r->rxSnapshotLastAttempts=attempt+1;}
            return true;
        }
        // The two reads disagreed. Never manufacture DONE or use this
        // image/payload. Acquire the same descriptor again, with a fresh
        // DONE probe and a fixed bound; no DMA writes or whole-map sync.
        r->rxSnapshotLastIndex=index;r->rxSnapshotLastProbe=done;
        r->rxSnapshotLastImage=out.hw[8];r->rxSnapshotLastAttempts=attempt+1;
        if(attempt+1<R::rxSnapshotAttempts){++r->rxSnapshotRetries;continue;}
        ++r->rxSnapshotExhausted;
        E::fail(r->engine,0x000c,"descriptor-done-regressed",out.hw[8],true,S::kDone,true,S::kDone);
        return false;
    }
    return false;
}

bool Ath9kPCIDevice::nextPassiveRXDone(){
    auto *r=_passiveRX;
    if(!r||r->cursor>=R::count||(r->streaming&&r->cursor==r->heldDescriptor))return false;
    if(!r->streaming&&(r->descriptor(r->cursor)->hw[8]&S::kDone))return true;
    uint32_t done=0;
    if(r->command->readBytes(r->cursor*R::stride+offsetof(Ath9k::AR9002LegacyRX::DMADescriptor,hw)+8*sizeof(uint32_t),&done,sizeof(done))!=sizeof(done)){
        E::fail(r->engine,0x000c,"descriptor-peek-short");return false;
    }
    if(Ath9k::AR9002RXPreflight::suspicious(done)){
        E::fail(r->engine,0x000c,"descriptor-peek-poison");return false;
    }
    if(done&S::kDone)return true;
    const uint32_t next=r->streaming?(r->cursor+1)%R::count:r->cursor+1;
    if(next>=R::count||next==r->heldDescriptor)return false;
    Ath9k::AR9002LegacyRX::DMADescriptor current,successor;
    if(!readRXDescriptor(r->cursor,current))return false;
    // Completion may become visible after the initial peek. It is ready
    // on its own; do not require a successor DONE (or even a non-null tail).
    if(current.hw[8]&S::kDone)return true;
    if(!current.link)return false;
    if(current.link!=r->descriptorDMA[next]){
        E::fail(r->engine,0x000c,"descriptor-lookahead-link");return false;
    }
    if(!readRXDescriptor(next,successor))return false;
    return (successor.hw[8]&S::kDone)!=0;
}

bool Ath9kPCIDevice::watchRXProgress(uint64_t now,bool progressed,bool timer){
    auto *r=_passiveRX;if(!r->streaming||!r->stationRequested)return true;
    if(r->engine.lastISR&E::kRXInterrupts)r->rxEvidenceMs=now; // Includes RXDESC; never TX-only IRQs.
    if(progressed){r->rxLastProgressMs=now;r->rxStallSinceMs=0;r->rxStallSamples=0;return true;}
    if(!timer)return true;
    // Silence on the channel is not evidence of a dead DMA engine. Require
    // repeated recent RX causes, multiple timer samples and zero progress.
    if(!r->rxEvidenceMs||now-r->rxEvidenceMs>100){r->rxStallSinceMs=0;r->rxStallSamples=0;return true;}
    if(!r->rxStallSinceMs)r->rxStallSinceMs=now;
    ++r->rxStallSamples;
    if(r->rxStallSamples>=3&&now-r->rxStallSinceMs>=R::rxNoProgressTimeoutMs){
        ++r->rxNoProgressRecoveries;requestRuntimeRecovery("rx-interrupts-without-descriptor-progress");return false;
    }
    return true;
}

bool Ath9kPCIDevice::kickPassiveRX(){
    auto *r=_passiveRX;
    if(!r||!r->streaming||!r->active||!r->lease||!r->engine.running||r->engine.failure||
        _passivePowerBlocked||_recoveryUncertain||!_pci||(_pci->configRead16(kIOPCIConfigCommand)&6U)!=6U){
        if(r)E::fail(r->engine,0x0008,"stream-lease-invalid");
        return false;
    }
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    if(!E::write(bus,0x0008,Ath9k::AR9002LegacyRX::kRXEnable,r->engine))return false;
    ++r->streamKicks;return true;
}

bool Ath9kPCIDevice::replenishPassiveRX(uint32_t completed){
    auto *r=_passiveRX;
    if(!r||!r->streaming||!r->active||!r->lease||!r->engine.running||r->engine.failure||
        _passivePowerBlocked||_recoveryUncertain||!_pci||(_pci->configRead16(kIOPCIConfigCommand)&6U)!=6U||
        completed>=R::count||completed!=r->cursor){
        if(r)E::fail(r->engine,0x000c,"descriptor-lease-invalid");
        return false;
    }
    // Linux buf_hold rule: never reinitialize the most recently completed
    // descriptor. Seeing its successor DONE releases the PREVIOUS hold.
    if(r->heldDescriptor!=R::noDescriptor){
        const auto held=r->heldDescriptor,tail=r->tailDescriptor;
        if(held>=R::count||held==completed||held==tail||tail>=R::count){E::fail(r->engine,0x000c,"descriptor-ownership");return false;}
        auto image=r->images[held];image.link=0;
        if(r->command->writeBytes(held*R::stride,&image,sizeof(image))!=sizeof(image)){
            E::fail(r->engine,0x000c,"descriptor-publish-short");return false;
        }
        OSSynchronizeIO();const uint32_t link=r->descriptorDMA[held];
        // Publish the initialized descriptor BEFORE connecting its DMA link.
        // Tail link is the only field modified on an owned descriptor.
        if(r->command->writeBytes(tail*R::stride,&link,sizeof(link))!=sizeof(link)){
            E::fail(r->engine,0x000c,"descriptor-link-short");return false;
        }
        OSSynchronizeIO();r->tailDescriptor=held;++r->descriptorsReplenished;
        if(!kickPassiveRX())return false;
    }
    r->heldDescriptor=completed;return true;
}

bool Ath9kPCIDevice::recyclePassiveRX(bool refreshNF)
{
    auto *r=_passiveRX;
    if (!r || !r->continuous || !r->active || !r->lease || _passivePowerBlocked || _recoveryUncertain) {
        stopPassiveRX("rx-recycle-preconditions-failed");return false;
    }
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    r->interrupt->disable();
    // Finish/abort the TX owner before touching global PCI Bus Master.
    // A timed-out queue stays mapped. First isolate RX/PCI, then consider
    // only the exact clean pending=1 signature for a proven full reset.
    const bool txSafe=stopStationTX(false);
    const bool stopped=E::stop(bus,r->engine);
    r->lastRecycleStopVerified=stopped;
    if((!txSafe||!stopped)&&(r->engine.resetRequired||T::resettablePending(r->latestTXStopReport))){
        if(recoverRXDMA())return false; // Fresh async INI/RX session owns the next callback.
    }
    if(!txSafe){r->retainedForSafety=true;stopPassiveRX("rx-recycle-tx-stop-failed");return false;}
    if (!stopped || r->engine.failure || (_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U) {
        r->retainedForSafety=!stopped;
        // Let the original transport attempt PHY-off if BME was cleared;
        // publishing the final report then quarantines the failed session.
        stopPassiveRX("rx-recycle-stop-failed");
        _recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();return false;
    }
    // Drain everything DONE after stop, before erasing any DMA image. A
    // periodic NF pause may happen with a partially consumed bank.
    if (r->command->synchronize(kIODirectionIn)!=kIOReturnSuccess) {
        stopPassiveRX("rx-recycle-cpu-sync-failed");return false;
    }
    OSSynchronizeIO();const uint64_t before=r->consumed;
    drainPassiveRX(static_cast<unsigned>(R::count));
    r->recycleDescriptors+=r->consumed-before;
    if(!r->active||!r->lease)return false;
    if(r->engine.failure){stopPassiveRX("rx-recycle-drain-failed");return false;}
    if(r->stationRequested && !r->stationConfigured && _iqIntegratedReport.iqValid &&
        !configureStationTX()){stopPassiveRX("station-tx-configure-failed");return false;}
    if(r->nativeKeyPending){
        if(!r->security||r->security->external||!r->station.config.hardwareRXCCMP||
           r->station.phase!=Ath9k::Station::Phase::Associated||r->cryptoEpoch==UINT64_MAX||
           !r->security->ccmp.pairwise.installed||r->keyUpdateInProgress){
            stopPassiveRX("native-rx-key-session-ended");return false;
        }
        r->keyUpdateInProgress=true;
        const bool programmed=programHardwareRXKeys();
        r->keyUpdateInProgress=false;
        if(!programmed){stopPassiveRX("native-rx-key-transaction-failed");return false;}
        ++r->cryptoEpoch;
        r->nativeKeyPending=false;
        setProperty("Ath9kCCMPRXHardwareEnabled",r->engine.hardwareDecrypt);
        setProperty("Ath9kCCMPKeyEpoch",r->cryptoEpoch,64);
    }
    if(refreshNF&&!loadPeriodicNF())return false;
    if(!applyTemperatureCompensation()){stopPassiveRX("temperature-compensation-failed");return false;}
    I::calibrationReport(_iqIntegratedReport);
    // The immutable template was validated at allocation. Its last link is
    // null. Only a proven idle device with BME off permits these CPU writes.
    bzero(r->bytes,R::totalBytes);
    for (size_t i=0;i<R::count;++i) memcpy(r->descriptor(i),&r->images[i],sizeof(r->images[i]));
    if (r->command->synchronize(kIODirectionOut)!=kIOReturnSuccess) {
        stopPassiveRX("rx-recycle-device-sync-failed");return false;
    }
    OSSynchronizeIO();r->cursor=0;r->rxBudgetPending=false;
    r->heldDescriptor=R::noDescriptor;r->tailDescriptor=R::count-1;
    r->rxDiscardUntilEnd=false;r->rxStallSinceMs=r->rxEvidenceMs=0;r->rxStallSamples=0;
    const auto &a=_iqIntegratedReport;Ath9k::AR9002PassiveRXGate::Conditions p;
    p.eepromValidated=_boardCalibrationValid;p.boardValuesApplied=a.digitalBoardWrites==16;
    p.olcApplied=a.analogWrites==(a.closedLoopPower?3U:4U)&&a.powerApplied;p.channelProgrammed=a.rfChannelPrepared;
    p.powerCalibrationApplied=a.powerApplied;p.txPermanentlyInhibited=!r->stationConfigured;
    p.regulatoryPowerEnforced=r->stationConfigured;p.calibrationComplete=a.iqValid&&a.preRXPreparationPassed;
    p.initialAGCAndNFComplete=a.preRXPreparationPassed;
    p.rxCalibrationSessionOwned=!a.failureValid&&!a.cleanupFailed;
    p.phyActive=a.phyActiveConfirmed&&!a.phyOffAttempted;
    p.ringDMA32Mapped=r->mapped;p.interruptHandlerReady=r->attached;
    p.dmaStopCanBeVerified=r->lastRecycleStopVerified&&
        (_pci->configRead16(kIOPCIConfigCommand)&6U)==2U;
    if (!r->pollingFallback) r->interrupt->enable();
    if (!E::restart(bus,p,r->descriptorDMA[0],r->engine,r->pollingFallback)) {
        stopPassiveRX("rx-recycle-start-failed");return false;
    }
    ++r->bankRecycles;r->programmedRXFilter=0;
    r->txBlocked=r->rfKillBlocked;
    r->status=r->pollingFallback?"continuous-beacon-rx-polling-fallback":"continuous-beacon-rx";
    return true;
}

bool Ath9kPCIDevice::applyTemperatureCompensation(){
    auto *r=_passiveRX;
    if(!r||!r->temperatureDue||!r->stationConfigured||!r->txACKed)return true;
    if(_iqIntegratedReport.closedLoopPower){r->temperatureDue=false;return true;}
    const E::Bus tx{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    if(r->engine.running&&(r->txInFlight||!T::idle(tx,r->txQueues)))return true; // defer without aborting TX
    {
        uint32_t rawPDADC=0;int32_t delta=0;Ath9k::RegisterPlan temperature;
        if(!passiveRead32(this,0xa264,&rawPDADC)||Ath9k::AR9002RXPreflight::suspicious(rawPDADC)||
            !Ath9k::AR9287PowerControl::temperature(_iqIntegratedReport.initialPDADC,
                _boardCalibration.eepromMinor>=2?_boardCalibration.temperatureSlope:0,rawPDADC,temperature,delta)){
            return false;}
        for(size_t i=0;i<temperature.count;++i){const auto &op=temperature.entries[i];uint32_t old=0;
            if(!passiveRead32(this,op.offset,&old)||!Ath9k::Ath9kKernelMMIO::write32(_powerMap,op.offset,
                Ath9k::RegisterPlan::apply(old,op)))return false;}
        r->temperatureDue=false;
        _iqIntegratedReport.temperatureWaitingForTX=temperature.count==0;
        _iqIntegratedReport.temperatureCompensationApplied=temperature.count!=0;
    }
    I::calibrationReport(_iqIntegratedReport);
    return true;
}

bool Ath9kPCIDevice::loadPeriodicNF(){
    auto *r=_passiveRX;
    if(!r||!r->lease||!r->active||_passivePowerBlocked||_recoveryUncertain)return false;
    auto &s=_iqIntegratedReport.asyncIQ;auto &cr=s.report;
    const N::Bus nb{this,passiveRead32,passiveNFWrite32,powerDelay,s.ht40,cr.nfExtensionFiltered,s.rxMask};N::Report nr;
    N::Result nf=N::Result::OK;
    if(r->engine.running&&r->stationConfigured){
        auto &pending=r->periodicNF;const uint64_t now=integratedNowMs(this);
        if(!pending.pending){
            nf=N::beginPeriodicLoad(nb,cr.nfFiltered,now,pending);
            if(nf==N::Result::OK)r->nfLoadStartConsumed=r->consumed;
        }
        if(nf==N::Result::OK){
            const bool deferred=pending.deferred;
            const auto progress=N::pollPeriodicLoad(nb,now,pending);
            if(progress==N::LoadProgress::Pending||progress==N::LoadProgress::Deferred){
                if(pending.deferred&&!deferred)++r->nfLoadsDeferred;
                if(pending.elapsedMs>=R::nfRecoveryTimeoutMs){
                    ++r->nfLoadTimeouts;r->nfTimeoutElapsedMs=pending.elapsedMs;
                    r->nfTimeoutRXProgress=r->consumed-r->nfLoadStartConsumed;
                    cr.iqValid=false;cr.result=C::Result::NFLoadTimeout;I::calibrationReport(_iqIntegratedReport);
                    requestRuntimeRecovery("periodic-nf-load-timeout");return false;
                }
                r->nfWaiting=true;return true; // valid IQ/link/keys remain intact
            }
            if(progress!=N::LoadProgress::Complete)nf=progress==N::LoadProgress::ReadFailure?
                N::Result::ReadFailure:progress==N::LoadProgress::InvalidTime?N::Result::InvalidInput:N::Result::WriteFailure;
        }
        nr=pending.report;
    }else nf=N::loadAndStartFiltered(nb,true,cr.nfFiltered,nr,N::UpdateMode::Periodic);
    if (nf!=N::Result::OK) {
        r->nfFailureOffset=nr.failureOffset;cr.failureValid=true;
        cr.failureOffset=nr.failureOffset;cr.result=C::nfError(nf);cr.iqValid=false;
        I::calibrationReport(_iqIntegratedReport);stopPassiveRX("rx-periodic-nf-load-failed");return false;
    }
    cr.nfLoaded=nr.loaded;cr.nfMaxCCAProgrammed=nr.maxCCAProgrammed;cr.nfStarted=nr.started;
    ++r->nfRefreshes;r->nfWaiting=false;r->nfDeadlineMs=0;r->temperatureDue=true;
    if(r->engine.running)++r->liveNFRefreshes;
    r->nextNFMs=integratedNowMs(this)+R::calibrationIntervalMs;
    I::calibrationReport(_iqIntegratedReport);return true;
}

bool Ath9kPCIDevice::maintainPassiveRX(uint64_t now,bool timer)
{
    // Short passive fast visits own no TX lease and cannot overwrite the
    // cached home IQ/NF context. Full/active visits calibrate normally.
    if(_advanced&&_advanced->background&&_advanced->background->fast&&
       _advanced->background->phase==Ath9kBackgroundState::Away)return true;
    auto *r=_passiveRX;auto &a=_iqIntegratedReport;auto &s=a.asyncIQ;auto &cr=s.report;
    const C::Bus cal{this,passiveRead32,passiveCalWrite32,powerDelay,integratedNowMs};
    if(timer&&r->periodicNF.pending&&!loadPeriodicNF())return false;
    // Linux loads periodic NF with RX active. It only touches AGC/CCA;
    // station maintenance must not stop RX/TX DMA every longcal interval.
    if (timer && r->continuous && !r->periodicNF.pending && now>=r->nextNFMs && !s.pending && !r->adcDC.pending) {
        if (!r->nfDeadlineMs) r->nfDeadlineMs=now+C::kAsyncIQMaxMs;
        const N::Bus nb{this,passiveRead32,nullptr,powerDelay,s.ht40,cr.nfExtensionFiltered,s.rxMask};
        const auto nf=N::collect(nb,s.nfHistory,cr.nfMeasured,cr.nfRaw,r->nfFailureOffset);
        r->nfWaiting=nf==N::Measurement::Pending;
        if(r->nfWaiting&&now>=r->nfDeadlineMs&&r->stationRequested){
            cr.iqValid=false;cr.result=C::Result::NFMeasurementTimeout;I::calibrationReport(a);
            requestRuntimeRecovery("periodic-nf-measurement-timeout");return false;
        }
        if (nf==N::Measurement::ReadFailure || nf==N::Measurement::OutOfRange ||
            (r->nfWaiting && now>=r->nfDeadlineMs)) {
            cr.failureValid=true;cr.failureOffset=r->nfFailureOffset;cr.iqValid=false;
            cr.result=nf==N::Measurement::ReadFailure?C::Result::ReadError:
                (nf==N::Measurement::OutOfRange?C::Result::NFInvalid:C::Result::NFMeasurementTimeout);
            I::calibrationReport(a);stopPassiveRX("rx-periodic-nf-measurement-failed");return false;
        }
        if (nf==N::Measurement::Complete) {
            for (unsigned i=0;i<2;++i){cr.nfFiltered[i]=s.nfHistory.median(i);if(s.ht40)cr.nfExtensionFiltered[i]=s.nfHistory.median(i+2);}
            cr.nfSamples=s.nfHistory.count;
            if(r->stationConfigured){if(!loadPeriodicNF())return false;}
            else if (!recyclePassiveRX(true)) return false;
        }
    }
    const auto *visit=_advanced?_advanced->background:nullptr;
    // A full directed visit needs IQ on its own channel. Other visits
    // leave the saved home-channel IQ context for the restore path.
    if(visit&&(visit->phase!=Ath9kBackgroundState::Away||!r->scanTX))return true;
    if(s.ht40&&!s.pending&&!r->nfWaiting&&!r->periodicNF.pending&&r->validFrames>r->calibrationRXBase){
        if(r->adcDC.pending){
            const auto progress=Ath9k::AR9287ADCDC::poll(cal,now,r->adcDC);
            if(progress==Ath9k::AR9287ADCDC::Progress::Failed){stopPassiveRX("adc-dc-calibration-failed");return false;}
            if(progress==Ath9k::AR9287ADCDC::Progress::Pending)return true;
        }else if(!r->adcDC.valid||now>=r->adcDC.next){
            if(!Ath9k::AR9287ADCDC::begin(cal,now,r->adcDC)){stopPassiveRX("adc-dc-start-failed");return false;}
            return true;
        }
    }
    const bool due=!r->iqStarted || (r->continuous && now>=r->nextIQMs);
    if (!s.pending && due && !r->nfWaiting && !r->periodicNF.pending && r->validFrames>r->calibrationRXBase && r->cursor<R::count &&
        (!r->txInFlight||r->stationConfigured)) {
        uint32_t agc=0;
        if (!C::read(cal,C::kAGC,agc,cr)) {
            I::calibrationReport(a);stopPassiveRX("rx-iq-agc-read-failed");return false;
        }
        r->iqWaitingForNF=(agc&N::kNF)!=0;
        if (r->iqWaitingForNF) {
            if (!r->nfDeadlineMs) r->nfDeadlineMs=now+C::kAsyncIQMaxMs;
            if (now>=r->nfDeadlineMs) {
                if(r->stationRequested){
                    cr.iqValid=false;cr.result=C::Result::NFMeasurementTimeout;I::calibrationReport(a);
                    requestRuntimeRecovery("iq-wait-nf-timeout");return false;
                }
                cr.failureValid=true;cr.failureOffset=C::kAGC;cr.result=C::Result::NFMeasurementTimeout;
                I::calibrationReport(a);stopPassiveRX("rx-iq-wait-nf-timeout");return false;
            }
            return true;
        }
        // NF cleared; reset only the waiting deadline, not its cadence.
        if (!r->nfWaiting) r->nfDeadlineMs=0;
        C::Preconditions p;p.ar9287HT20=true;p.ht40=s.ht40;p.rfChannelBoardApplied=a.rfChannelPrepared;
        p.phyActiveConfirmed=true;p.txDisabled=true;p.explicitlyAuthorized=_integratedCalAuthorized;
        p.txDisabled=!r->stationConfigured;p.operationalDMASerialized=r->stationConfigured&&r->txMapped;
        p.frequencyMHz=static_cast<uint16_t>(a.channelFrequencyMHz);p.resetGeneration=_resetGeneration;
        p.rxFramePathActive=true;p.rxOnlyDMAMappingVerified=r->mapped&&r->engine.running;
        const auto started=C::startIQOnRX(cal,p,s);
        if (started!=C::AsyncResult::Pending) {
            I::calibrationReport(a);stopPassiveRX("rx-iq-start-failed");return false;
        }
        r->iqStarted=true;++r->iqAttempts;I::calibrationReport(a);
    }
    if (timer && s.pending && r->iqStarted) {
        ++r->iqTimerPolls;
        const auto iq=C::poll(cal,s,r->continuous);I::calibrationReport(a);
        if (iq==C::AsyncResult::RetryLater) r->nextIQMs=now+R::iqRetryIntervalMs;
        else if (iq==C::AsyncResult::Complete) r->nextIQMs=now+R::iqValidityIntervalMs;
        else if (iq!=C::AsyncResult::Pending) {stopPassiveRX("rx-iq-calibration-failed");return false;}
    }

    return true;
}

void Ath9kPCIDevice::stopPassiveRX(const char *reason,PassiveStopMode mode)
{
    auto *r=_passiveRX;if(!r)return;
    if(mode==PassiveStopMode::RuntimeTXFailure&&_control&&_control->owned&&_control->cancel)
        mode=PassiveStopMode::ControlIdle;
    finishDisconnectTX("radio-stopped");
    cancelStationTXTimer();
    // A planned retune preserves the SME transaction (including background
    // scans). Fault/teardown invalidates it before state or keys disappear.
    if(mode!=PassiveStopMode::ControlRetune){
        abortBackgroundScan();
        invalidateExternalAssociation(4,nullptr,0,reason);
    }
    if(!r->lease)return;
    if (r->interrupt) r->interrupt->disable();
    if (_iqTimer) _iqTimer->cancelTimeout();
    // Abort IQ while its live-RX access lease is still valid; then stop DMA,
    // clear Bus Master and finally turn PHY off using the original transport.
    auto &a=_iqIntegratedReport;
    if(r->active&&r->adcDC.pending){const C::Bus cal{this,passiveRead32,passiveCalWrite32,powerDelay,integratedNowMs};
        if(!Ath9k::AR9287ADCDC::abort(cal,r->adcDC))E::fail(r->engine,r->adcDC.failedOffset,"adc-dc-abort-failed");}
    if (r->active && a.asyncIQ.pending) {
        const C::Bus cal{this,passiveRead32,passiveCalWrite32,powerDelay,integratedNowMs};
        C::abort(cal,a.asyncIQ);I::calibrationReport(a);
    }
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    const bool controlledTX=(mode==PassiveStopMode::ControlRetune||mode==PassiveStopMode::ControlIdle)&&
        _control&&_control->owned&&r->stationConfigured&&r->txMapped;
    // Defer quarantine only for a station-owned planned stop, until RX/IRQ/
    // PCI isolation and the exact existing TX reset signature are evaluated.
    const bool txSafe=stopStationTX(!controlledTX);
    const bool safe=E::stop(bus,r->engine);
    // Evaluate the allowed reset signatures before making quarantine sticky.
    // Runtime TX service cleanup may recover only a known RX stop with TX idle.
    if(mode!=PassiveStopMode::Quarantine&&(!safe||!txSafe)&&!a.failureValid&&!a.cleanupFailed){
        if(mode==PassiveStopMode::RuntimeTXFailure&&txSafe){
            ++r->runtimeRecoveryRequests;r->runtimeRecoveryReason=reason;
        }
        if(recoverRXDMA(false,mode))return;
    }
    if(safe&&txSafe&&r->hardwareKeys.erasureRequired){
        r->keyProgramming=true;const E::Bus keyBus{this,passiveRead32,keyCacheWrite32,passiveBusMaster,powerDelay};
        bool erased=true;for(unsigned i=0;i<=4;++i)erased=Ath9k::AR9287KeyCache::clear(keyBus,i)&&erased;r->keyProgramming=false;
        r->hardwareKeys.invalidate();r->hardwareKeys.erasureRequired=!erased;
        if(!erased){E::fail(r->engine,0x8880,"hardware-key-erase-failed");r->retainedForSafety=true;}
    }
    r->active=false;r->status=reason;r->retainedForSafety=r->retainedForSafety||!safe||!txSafe;
    r->station.disable();r->fragments.reset();r->reorder.reset();r->blockAck.reset();r->txBAProgressMask=0;r->txBAProgressPending=false;r->htRuntimeConfigured=false;if(r->security)r->security->reset();stationLinkUpdate();
    setProperty("Ath9kStationSecurityStatus",r->security?"stopped":"disabled");
    const uint64_t now=integratedNowMs(this);
    if (now>=r->startedMs) r->elapsedMs=now-r->startedMs;
    // Both transports require physical BME off. Never weaken the original
    // integrated MMIO policy to allow a still-bus-mastering device.
    if (r->engine.busMasterOff) {
        const I::Bus ib{this,integratedRead32,integratedWrite32,powerDelay,integratedNowMs};
        (void)I::phyOff(ib,a);
    } else {a.cleanupFailed=true;a.cleanupFailedOffset=0x0008;}
    if (!safe||!txSafe) {
        a.cleanupFailed=true;
        if (!a.cleanupFailedOffset) a.cleanupFailedOffset=!txSafe?0x0880:
            (r->engine.failedOffset?r->engine.failedOffset:0x0008);
    }
    a.stage=I::Stage::Complete;
    a.result=(a.failureValid || a.cleanupFailed) ? I::Result::PHYCalibrationFailure :
        (a.iqValid ? I::Result::PHYCalStepsCompleteNotOperational :
        (a.asyncIQ.report.iqRetryPending ? I::Result::PHYIQRetryPending :
        (r->iqStarted ? I::Result::PHYCalibrationCancelled : I::Result::PreRXReadyIQDeferred)));
    a.preparationPassed=a.preRXPreparationPassed&&a.iqValid&&
        !a.failureValid&&!a.cleanupFailed;
    _operationalRecoverable=(r->stationRequested||(_control&&_control->owned))&&safe&&txSafe&&!r->engine.failure&&a.phyOffConfirmed&&
        !a.failureValid&&!a.cleanupFailed&&!r->retainedForSafety&&!_recoveryUncertain;
    if(safe&&txSafe)(void)_hardwareLifecycle.stop();else _hardwareLifecycle.recoveryUncertain();
    r->lease=false;_integratedAsyncPending=false;
    publishIntegratedINIReport(a);
    setProperty("Ath9kRecoveryState",_passivePowerBlocked?"system-power-transition":
        (_recoveryUncertain||r->retainedForSafety)?"runtime-stopped-power-cycle-required":
        _operationalRecoverable?"runtime-stopped-verified-reset-required":"runtime-stopped-not-recoverable");
    publishPassiveRX();
    _integratedRunning=false;_integratedPHYAuthorized=false;_integratedCalAuthorized=false;
    IOLog("Ath9kMac: passive RX %s, frames=%llu beacons=%llu BSS=%u IRQ=%llu DMAstop=%s\n",
        reason,static_cast<unsigned long long>(r->validFrames),static_cast<unsigned long long>(r->beacons),
        r->bssCount,static_cast<unsigned long long>(r->irqOwned),safe?"verified":"unverified");
}

void Ath9kPCIDevice::releasePassiveRX()
{
    auto *r=_passiveRX;if (!r) return;
    cancelStationTXTimer();
    if(r->txTimer){
        if(r->txTimerAttached&&_iqWorkLoop)_iqWorkLoop->removeEventSource(r->txTimer);
        r->txTimer->release();r->txTimer=nullptr;r->txTimerAttached=false;
    }
    if(r->security){delete r->security;r->security=nullptr;}r->hardwareKeys.invalidate();
    if (r->interrupt) {
        r->interrupt->disable();
        if (r->attached && _iqWorkLoop) _iqWorkLoop->removeEventSource(r->interrupt);
        r->interrupt->release();r->interrupt=nullptr;r->attached=false;
    }
    // Also cover an initialization blocked before the RX engine was armed.
    // The OS MSI registration may have set BME independently of our engine.
    if (r->irqRegistrationAttempted && !passiveBusMaster(this,false))
        r->retainedForSafety=true;
    if (r->lease || r->retainedForSafety ||
        (r->engine.busMasterAttempted && !r->engine.stopped)) {
        // Retain wired memory AND its IOVM mapping if stop cannot be proven.
        // Releasing either could turn an outstanding PCI write into UAF.
        IOLog("Ath9kMac: unverified RX stop: retaining DMA mapping until power cycle\n");
        r->retainedForSafety=true;_passiveRX=nullptr;return;
    }
    if(r->txCommand){
        if(r->txCommandPrepared)(void)r->txCommand->complete();
        (void)r->txCommand->clearMemoryDescriptor(false);r->txCommand->release();
    }
    if(r->txMemory){if(r->txMemoryPrepared)(void)r->txMemory->complete();r->txMemory->release();}
    if (r->command) {
        if (r->commandPrepared) (void)r->command->complete();
        (void)r->command->clearMemoryDescriptor(false);r->command->release();
    }
    if (r->mapper) r->mapper->release();
    if (r->memory) {
        if (r->memoryPrepared) (void)r->memory->complete();
        r->memory->release();
    }
    delete r;_passiveRX=nullptr;
}
