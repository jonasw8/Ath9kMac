#include "Ath9kRuntime.hpp"
#include "../Hardware/80211/TXAMSDU.hpp"
#include "../Hardware/Families/AR9002/AR9287Regulatory.hpp"

namespace {
uint8_t saeTransaction(const uint8_t *frame,size_t length){
    if(length<30||frame[0]!=0xb0||W::le16(frame+24)!=3)return 0;
    const auto transaction=W::le16(frame+26);
    return transaction==1||transaction==2?uint8_t(transaction):0;
}
uint32_t txFrameRateKbps(const T::Descriptor &image,uint8_t code,unsigned series){
    // TX descriptor AR_GI and AR_2040 bits for the final retry series.
    const uint32_t flags=image.control[7]>>(series*5U);
    return Ath9k::HT20::frameRateKbps(code,(flags&2U)!=0,(flags&1U)!=0);
}
}

bool Ath9kPCIDevice::stationTXOperational() const {
    return _passiveRX&&_passiveRX->active&&_passiveRX->stationConfigured&&_networkEnabled&&
        !_passivePowerBlocked&&!_recoveryUncertain&&!_passiveRX->rfKillBlocked;
}

void Ath9kPCIDevice::cancelStationTXTimer(){
    auto *r=_passiveRX;if(!r)return;
    r->txTimerArmed=false;
    if(r->txTimer){r->txTimer->cancelTimeout();r->txTimer->disable();}
}

bool Ath9kPCIDevice::armStationTXTimer(){
    auto *r=_passiveRX;if(!r)return true;
    const bool needed=r->txCompletionPollMs&&stationTXOperational()&&r->lease&&r->txMapped&&
        r->engine.running&&!r->engine.failure&&!r->txBlocked&&(r->txInFlight||r->txCount);
    if(!needed){cancelStationTXTimer();return true;}
    // An output burst must not postpone an already armed deadline.
    if(r->txTimerArmed)return true;
    const uint64_t now=integratedNowMs(this);
    if(!r->txTimer||!r->txTimerAttached||now>UINT64_MAX-r->txCompletionPollMs){
        ++r->txTimerFailures;publishStationTXFailure("tx-completion-timer-unavailable");return false;}
    r->txTimer->enable();
    if(r->txTimer->setTimeoutMS(r->txCompletionPollMs)!=kIOReturnSuccess){
        ++r->txTimerFailures;cancelStationTXTimer();
        publishStationTXFailure("tx-completion-timer-scheduling-failed");return false;}
    r->txTimerDueMs=now+r->txCompletionPollMs;r->txTimerArmed=true;++r->txTimerArms;return true;
}

void Ath9kPCIDevice::stationTXTimerCallback(OSObject *owner,IOTimerEventSource *sender){
    auto *d=OSDynamicCast(Ath9kPCIDevice,owner);auto *r=d?d->_passiveRX:nullptr;
    if(!r||sender!=r->txTimer)return;
    WorkDuration duration{workClockUs(),r->txTimerMaxUs,&r->txTimerTotalUs,&r->txTimerCalls};
    if(!r->txTimerArmed){++r->txTimerIgnored;return;}
    r->txTimerArmed=false;
    if(!d->stationTXOperational()||!r->lease||!r->txMapped||!r->engine.running||r->engine.failure||r->txBlocked){
        d->cancelStationTXTimer();++r->txTimerIgnored;return;}
    const uint64_t now=integratedNowMs(d);
    if(now<r->lastServiceMs||now<r->txTimerLastServiceMs){
        d->publishStationTXFailure("tx-completion-timer-clock-invalid");
        d->stopPassiveRX("tx-completion-timer-clock-invalid");return;}
    r->txTimerLastServiceMs=now;
    if(now>r->txTimerDueMs&&now-r->txTimerDueMs>r->txTimerMaxLatenessMs)
        r->txTimerMaxLatenessMs=now-r->txTimerDueMs;
    const auto completed=r->txCompleted;
    if(!d->serviceStationTX(now,true,3)){
        if(r->active)d->stopPassiveRX("station-tx-timer-service-failed",PassiveStopMode::RuntimeTXFailure);
        return;
    }
    if(r->txCompleted==completed)++r->txTimerNoProgress;
}

void Ath9kPCIDevice::recordStationTXBatchCompletion(){
    auto *r=_passiveRX;if(!r||!r->txBatchLaunchedUs)return;
    const auto now=workClockUs();if(now<r->txBatchLaunchedUs)return;
    const auto elapsed=now-r->txBatchLaunchedUs;++r->txObservedBatches;r->txBatchObservedTotalUs+=elapsed;
    if(elapsed>r->txBatchObservedMaxUs)r->txBatchObservedMaxUs=elapsed;
}

bool Ath9kPCIDevice::prepareStationTX() {
    auto *r=_passiveRX;if (!r || !r->stationRequested) return false;
    r->status="station-tx-prepare-failed";
    if(_control&&_control->owned)return applyControlStation()&&prepareStationTXMemory();
    r->useLegacyRateControl=getProperty("Ath9kLegacyRateControl")!=kOSBooleanFalse;
    const auto *batch=OSDynamicCast(OSNumber,getProperty("Ath9kTXBatchLimit"));
    // Preserve the validated default for configurations predating the expanded ring.
    r->txBatchLimit=batch!=nullptr?batch->unsigned32BitValue():16U;
    if(!r->txBatchLimit||r->txBatchLimit>R::txHardwareSlots){r->status="station-invalid-tx-batch-limit";return false;}
    const auto *poll=OSDynamicCast(OSNumber,getProperty("Ath9kTXCompletionPollMs"));
    r->txCompletionPollMs=poll!=nullptr?poll->unsigned32BitValue():1U;
    if(r->txCompletionPollMs>20){r->status="station-invalid-tx-completion-poll-ms";return false;}
    const auto *threshold=OSDynamicCast(OSNumber,getProperty("Ath9kStationRTSThreshold"));
    const unsigned rtsThreshold=threshold!=nullptr?threshold->unsigned32BitValue():2347U;
    if(rtsThreshold>2347){r->status="station-invalid-rts-threshold";return false;}
    r->txRTSThreshold=uint16_t(rtsThreshold);
    W::Config cfg;memcpy(cfg.mac,_macAddress,6);
    const auto *ssid=OSDynamicCast(OSString,getProperty("Ath9kStationSSID"));
    const auto *bssid=OSDynamicCast(OSString,getProperty("Ath9kStationBSSID"));
    const auto *channel=OSDynamicCast(OSNumber,getProperty("Ath9kAR9287DiagnosticChannel"));
    const char *s=ssid?ssid->getCStringNoCopy():nullptr,*b=bssid?bssid->getCStringNoCopy():nullptr;
    const auto hex=[](char c)->int {if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;
        if(c>='A'&&c<='F')return c-'A'+10;
        return -1;};
    if (!s || !b || strlen(s)>32 || strlen(b)!=17) {r->status="station-invalid-configuration";return false;}
    cfg.ssidLength=uint8_t(strlen(s));memcpy(cfg.ssid,s,cfg.ssidLength);
    const unsigned configuredChannel=channel!=nullptr?channel->unsigned32BitValue():1U;
    if(configuredChannel<1||configuredChannel>13){r->status="station-invalid-channel";return false;}
    cfg.channel=uint8_t(configuredChannel);cfg.enabled=true;
    const auto *countryProperty=OSDynamicCast(OSString,getProperty("Ath9kStationCountry"));
    const char *country=countryProperty?countryProperty->getCStringNoCopy():"00";
    const auto *requested=OSDynamicCast(OSNumber,getProperty("Ath9kStationPowerLimitTwiceDb"));
    Ath9k::AR9287PowerControl::Plan preflightPower;
    if(Ath9k::AR9287Regulatory::prepare(_boardCalibration,country,cfg.channel,
        requested!=nullptr?requested->unsigned32BitValue():63,r->regulatory,preflightPower)!=Ath9k::Regulatory::Result::Ready){
        setProperty("Ath9kStationRegulatoryStatus",Ath9k::Regulatory::name(r->regulatory.result));
        r->status=Ath9k::Regulatory::name(r->regulatory.result);return false;}
    cfg.secure=getProperty("Ath9kStationWPA2")==kOSBooleanTrue;
    cfg.allowTKIPGroup=cfg.secure;
    cfg.hardwareRXCCMP=cfg.secure&&getProperty("Ath9kAR9287HardwareCCMPRX")==kOSBooleanTrue;
    cfg.htEnabled=getProperty("Ath9kStationHT20")!=kOSBooleanFalse&&
        (Ath9kRuntime::ht9287Capabilities(_boardCalibration.opCapFlags)&Ath9kCapHT20);
    const auto htProfile=Ath9kHTRadioProfile(_boardCalibration.rxMask,_boardCalibration.txMask,true,false,
        getProperty("Ath9kAR9287LargeRX")!=kOSBooleanFalse,false,true);
    cfg.setHTProfile(htProfile);
    cfg.powerSave=getProperty("Ath9kStationPowerSave")==kOSBooleanTrue;
    cfg.uapsd=cfg.powerSave&&getProperty("Ath9kUAPSD")==kOSBooleanTrue;
    cfg.amsduEnabled=getProperty("Ath9kStationTXAMSDU")==kOSBooleanTrue;
    for (unsigned i=0;i<6;++i) {
        const int hi=hex(b[i*3]),lo=hex(b[i*3+1]);
        if(hi<0||lo<0||(i<5&&b[i*3+2]!=':'))return false;
        cfg.bssid[i]=uint8_t(hi*16+lo);
    }
    if (!r->station.configure(cfg))return false;
    if(cfg.secure){
        const auto *key=OSDynamicCast(OSString,getProperty("Ath9kStationPSK"));
        const char *psk=key?key->getCStringNoCopy():nullptr;
        if(!psk||strlen(psk)!=64)return false;
        r->security=new Ath9kSecuritySession;if(!r->security)return false;
        for(unsigned i=0;i<32;++i){const int hi=hex(psk[i*2]),lo=hex(psk[i*2+1]);
            if(hi<0||lo<0)return false;
            r->security->pmk[i]=uint8_t(hi*16+lo);}
        removeProperty("Ath9kStationPSK");
    }
    r->station.disable(); // Network interface enable grants association.
    if(!prepareStationTXMemory())return false;
    if(_networkEnabled)r->station.enable();
    return true;
}

bool Ath9kPCIDevice::prepareStationTXMemory(){
    auto *r=_passiveRX;if(!r)return false;
    if(r->txMapped)return true;
    const auto *poll=OSDynamicCast(OSNumber,getProperty("Ath9kTXCompletionPollMs"));
    r->txCompletionPollMs=poll!=nullptr?poll->unsigned32BitValue():1U;
    if(r->txCompletionPollMs>20)return false;
    if(r->txCompletionPollMs){
        r->txTimer=IOTimerEventSource::timerEventSource(this,stationTXTimerCallback);
        if(!r->txTimer){r->status="station-tx-completion-timer-create-failed";return false;}
        if(_iqWorkLoop->addEventSource(r->txTimer)!=kIOReturnSuccess){
            r->status="station-tx-completion-timer-attach-failed";return false;}
        r->txTimerAttached=true;
    }
    r->txMemory=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,R::txMemoryBytes,4096);
    if(!r->txMemory)return false;
    r->txBytes=static_cast<uint8_t *>(r->txMemory->getBytesNoCopy());
    if(!r->txBytes||r->txMemory->prepare()!=kIOReturnSuccess)return false;
    r->txMemoryPrepared=true;bzero(r->txBytes,R::txMemoryBytes);
    r->txCommand=IODMACommand::withSpecification(kIODMACommandOutputHost32,32,4096,IODMACommand::kMapped,0,4,r->mapper);
    if(!r->txCommand||r->txCommand->setMemoryDescriptor(r->txMemory,false)!=kIOReturnSuccess||
        r->txCommand->prepare()!=kIOReturnSuccess)return false;
    r->txCommandPrepared=true;
    for(unsigned slot=0;slot<R::txHardwareSlots;++slot)for(unsigned part=0;part<2;++part){
        UInt64 offset=slot*R::txSlotStride+(part?2048:0);IODMACommand::Segment32 seg={};UInt32 count=1;
        if(r->txCommand->gen32IOVMSegments(&offset,&seg,&count)!=kIOReturnSuccess||count!=1||
            !seg.fIOVMAddr||(seg.fIOVMAddr&3U)||seg.fLength<(part?2048:sizeof(T::Descriptor))||
            uint64_t(seg.fIOVMAddr)+(part?2048:sizeof(T::Descriptor))>(1ULL<<32))return false;
        if(part)r->txBufferDMAs[slot]=seg.fIOVMAddr;else r->txDescriptorDMAs[slot]=seg.fIOVMAddr;
    }
    if(!T::validateSlots(r->txDescriptorDMAs,r->txBufferDMAs,R::txHardwareSlots))return false;
    r->txDescriptorDMA=r->txDescriptorDMAs[0];r->txBufferDMA=r->txBufferDMAs[0];
    r->txMapped=true;r->txStopVerified=true;
    return true;
}

bool Ath9kPCIDevice::stationWrite32(void *ctx,uint32_t off,uint32_t value) {
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    const uint32_t abortBits=T::abortMask(off);
    const bool cleanup=off==0x0880||(r&&r->txBlocked&&abortBits);
    if(!r||!d->_devicePowerOn||!r->lease||(!r->stationRequested&&!cleanup)||!r->txMapped||!d->_pci||
        ((d->_recoveryUncertain||d->_passivePowerBlocked)&&!cleanup)||!T::writable(off)||
        !(d->_pci->configRead16(kIOPCIConfigCommand)&2U))return false;
    if(!d->wakeStationRadio())return false;
    if((off==0x0880||off==0x0840)&&(value&~uint32_t(r->txQueues)))return false;
    if(off==T::kTXCFG){
        uint32_t old=0;const unsigned level=(value&T::kFIFOTriggerMask)>>4;
        if(!T::idle({ctx,passiveRead32,stationWrite32,passiveBusMaster,powerDelay},r->txQueues)||
            !passiveRead32(ctx,off,&old)||Ath9k::AR9002RXPreflight::suspicious(old)||
            ((old^value)&~(T::kFIFOTriggerMask|T::kTXDMAMask))||
            (value&T::kTXDMAMask)!=5U||level<T::kFIFOInitial||level>T::kFIFOMaximum)return false;
    }
    if(abortBits){
        uint32_t old=0;
        if(!r->txBlocked||!passiveRead32(ctx,off,&old)||
            Ath9k::AR9002RXPreflight::suspicious(old)||((old^value)&~abortBits))return false;
    }
    return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,value);
}

bool Ath9kPCIDevice::configureStationTX() {
    auto *r=_passiveRX;
    const bool live=r&&r->streaming&&r->active&&r->engine.running&&!r->engine.failure&&
        _pci&&(_pci->configRead16(kIOPCIConfigCommand)&6U)==6U;
    const bool paused=r&&r->engine.stopped&&r->engine.busMasterOff;
    if(!r||!r->stationRequested||!r->txMapped||!_iqIntegratedReport.iqValid||(_iqIntegratedReport.asyncIQ.ht40&&!r->adcDC.valid)||
        (!paused&&!live)||r->txInFlight||_recoveryUncertain||_passivePowerBlocked)return false;
    const auto *countryProperty=OSDynamicCast(OSString,getProperty("Ath9kStationCountry"));
    const char *country=countryProperty?countryProperty->getCStringNoCopy():"00";
    const auto *limit=OSDynamicCast(OSNumber,getProperty("Ath9kStationPowerLimitTwiceDb"));
    r->txLiveChaining=getProperty("Ath9kAR9287ExperimentalTXChaining")==kOSBooleanTrue;
    Ath9k::AR9287PowerControl::Plan plan;
    if(Ath9k::AR9287Regulatory::prepare(_boardCalibration,country,r->station.config.channel,
        limit!=nullptr?limit->unsigned32BitValue():63,r->regulatory,plan,r->station.config.secondary)!=Ath9k::Regulatory::Result::Ready){
        setProperty("Ath9kStationTXStatus",Ath9k::Regulatory::name(r->regulatory.result));return false;}
    if(_iqIntegratedReport.channelFrequencyMHz!=2407U+5U*r->station.config.channel){
        setProperty("Ath9kStationTXStatus","regulatory-channel-does-not-match-phy");return false;}
    for(size_t i=0;i<plan.registers.count;++i){const auto &op=plan.registers.entries[i];uint32_t old=0;
        if(!passiveRead32(this,op.offset,&old)||Ath9k::AR9002RXPreflight::suspicious(old)||
            !Ath9k::Ath9kKernelMMIO::write32(_powerMap,op.offset,(old&~op.mask)|op.bits))return false;
    }
    const E::Bus tx{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    // INI resets AR_TXCFG. Restore our learned trigger on every verified
    // reconfiguration, including reset/resume, before granting station TX.
    if(!T::configureFIFO(tx,r->txFIFO,r->txQueues)||!T::configure(tx,r->station.config.mac,r->station.config.bssid))return false;
    const E::Bus ani{this,passiveRead32,aniWrite32,passiveBusMaster,powerDelay};
    if(!Ath9k::AR9002ANI::initialize(ani,r->ani,integratedNowMs(this)))return false;
    r->txPower=uint8_t(plan.scaledLimit+10);if(r->txPower>63)r->txPower=63;
    r->programmedRXFilter=0x17;r->programmedBEcwMin=r->programmedBEcwMax=0;r->programmedBEaifs=0;
    r->stationConfigured=true;r->engine.station=true;r->engine.ackEnabled=_networkEnabled&&!r->rfKillBlocked;
    if(live){
        const E::Bus rx{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
        // IQ is valid and TX is idle. Enable station filtering/ACK policy
        // without RXD, global BME-off or rewriting any RX descriptor.
        const uint32_t crypto=r->engine.hardwareDecrypt?8U:E::kSoftwareCrypto;
        const uint32_t policy=crypto|(_networkEnabled&&!r->rfKillBlocked?0:E::kNoACKCTS);
        if(!E::expect(rx,0x8048,0,E::kRXGuard,r->engine)||
            !E::write(rx,E::kIMR,E::kRXInterrupts|E::kTXInterrupts,r->engine)||
            !E::write(rx,0x803c,0x17,r->engine)||
            !E::rmw(rx,0x8048,E::kNoACKCTS|E::kSoftwareCrypto,crypto|(_networkEnabled&&!r->rfKillBlocked?0:E::kNoACKCTS),r->engine)||
            !E::expect(rx,0x8048,policy,E::kNoACKCTS|E::kSoftwareCrypto,r->engine)||
            !E::expect(rx,E::kIMR,E::kRXInterrupts|E::kTXInterrupts,0xffffffffU,r->engine)||
            !E::expect(rx,0x803c,0x17,0xffffffffU,r->engine))return false;
    }
    setProperty("Ath9kStationPowerPolicy","country-eeprom-ctl-targets-development-ceiling");
    setProperty("Ath9kStationRegulatoryPolicyComplete",true);
    setProperty("Ath9kStationCountry",r->regulatory.country);
    setProperty("Ath9kStationEEPROMCountry",r->regulatory.boardCountry);
    setProperty("Ath9kStationRegulatoryStatus",Ath9k::Regulatory::name(r->regulatory.result));
    setProperty("Ath9kStationRegulatoryScope","ar9287-2g-ht20-ht40-pinned-regdb-no-world-noir-lift");
    setProperty("Ath9kStationRegulatoryRXMask",static_cast<UInt64>(r->regulatory.rxMask),16);
    setProperty("Ath9kStationRegulatoryTXMask",static_cast<UInt64>(r->regulatory.txMask),16);
    setProperty("Ath9kStationCountryEIRPTwiceDb",static_cast<UInt64>(r->regulatory.countryLimit),8);
    setProperty("Ath9kStationEEPROMEIRPTwiceDb",static_cast<UInt64>(r->regulatory.boardLimit),8);
    setProperty("Ath9kStationRegulatoryEIRPTwiceDb",static_cast<UInt64>(r->regulatory.powerLimit),8);
    setProperty("Ath9kStationRegulatoryDB",Ath9k::Regulatory::Tables::databaseCommit);
    setProperty("Ath9kStationPowerCfgCTL",static_cast<UInt64>(r->regulatory.cfgCTL),8);
    setProperty("Ath9kStationPowerRequestedTwiceDb",static_cast<UInt64>(r->regulatory.requestedLimit),8);
    for(unsigned i=0;i<3;++i){char key[64];snprintf(key,sizeof(key),"Ath9kStationPowerCTLLimit%uTwiceDb",i);setProperty(key,static_cast<UInt64>(plan.ctlLimit[i]),8);}
    for(unsigned i=0;i<12;++i){
        const uint8_t map[]={0,1,2,0,0,3,0,0,0,1,2,3};
        const uint8_t value=Ath9k::LegacyTXPolicy::cck(LRC::codes[i])?plan.cck[map[i]]:plan.ofdm[map[i]];
        char key[64];snprintf(key,sizeof(key),"Ath9kStationPowerRate%uTwiceDb",LRC::kbps(LRC::codes[i]));setProperty(key,static_cast<UInt64>(value),8);
    }
    for(unsigned i=0;i<16;++i){char key[64];snprintf(key,sizeof(key),"Ath9kStationPowerMCS%uTwiceDb",i);
        setProperty(key,static_cast<UInt64>(r->station.config.secondary?plan.ht40[i%8]:plan.ht20[i%8]),8);}
    setProperty("Ath9kStationAppliedPowerLimitTwiceDb",static_cast<UInt64>(plan.scaledLimit),8);
    setProperty("Ath9kStationTXStatus","configured");return true;
}

bool Ath9kPCIDevice::aniWrite32(void *ctx,uint32_t off,uint32_t value){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    return r&&r->lease&&r->stationRequested&&r->txMapped&&!d->_recoveryUncertain&&
        !d->_passivePowerBlocked&&d->_pci&&(d->_pci->configRead16(kIOPCIConfigCommand)&2U)&&
        Ath9k::AR9002ANI::writable(off)&&d->wakeStationRadio()&&Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,value);
}

bool Ath9kPCIDevice::keyCacheWrite32(void *ctx,uint32_t off,uint32_t value){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    if(!r||!r->keyProgramming||!r->lease||!d->_devicePowerOn||d->_systemSleeping||
       d->_passivePowerBlocked||d->_recoveryUncertain||!d->_pci||!d->_powerMap||
       !(d->_pci->configRead16(kIOPCIConfigCommand)&2U))return false;
    const E::Bus bus{ctx,passiveRead32,keyCacheWrite32,passiveBusMaster,powerDelay};
    if(!T::idle(bus,r->txQueues)||!d->wakeStationRadio())return false;
    if(off==0x8060){uint32_t old=0;
        if(!r->keyUpdateInProgress||!r->engine.stopped||!passiveRead32(ctx,off,&old)||((old^value)&0xffffU))return false;
    }else if(off==0x8048){uint32_t old=0;
        if(!passiveRead32(ctx,off,&old)||Ath9k::AR9002RXPreflight::suspicious(old)||((old^value)&~(r->keyUpdateInProgress?0x18U:8U)))return false;
    }else if(off<Ath9k::AR9287KeyCache::base(r->keyUpdateInProgress||r->engine.stopped?0:4)||off>Ath9k::AR9287KeyCache::base(4)+28||(off&3U))return false;
    return Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,value);
}
bool Ath9kPCIDevice::beginHardwareKeyUpdate(){
    auto *r=_passiveRX;if(!r||r->keyUpdateInProgress||!r->active||!r->lease||r->retainedForSafety)return false;
    if(r->interrupt)r->interrupt->disable();
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    const bool tx=stopStationTX(false),rx=E::stop(bus,r->engine);
    if(!tx||!rx||r->engine.failure||(_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U){
        controlFailure("hardware-key-dma-stop-unverified");return false;}
    if(r->command->synchronize(kIODirectionIn)!=kIOReturnSuccess){controlFailure("hardware-key-cpu-sync-failed");return false;}
    OSSynchronizeIO();drainPassiveRX(static_cast<unsigned>(R::count));
    if(!r->active||!r->lease)return false;
    if(r->engine.failure){controlFailure("hardware-key-drain-failed");return false;}
    const bool session=r->security&&(r->security->external?
        (_advanced&&_advanced->active&&r->station.config.externalMLME):
        (!r->station.config.externalMLME&&r->station.config.hardwareRXCCMP&&r->security->authorized&&
         !r->nativeKeyPending&&r->security->ccmp.pairwise.installed&&
         r->station.phase==Ath9k::Station::Phase::Associated));
    if(!session){
        // The last old-ring completion may itself revoke this association.
        stopPassiveRX("hardware-key-session-ended",PassiveStopMode::ControlIdle);return false;
    }
    r->keyUpdateInProgress=true;return true;
}
bool Ath9kPCIDevice::programHardwareRXKeys(){
    auto *r=_passiveRX;if(!r||!r->keyUpdateInProgress||!r->engine.stopped||!r->engine.dmaIdle||
       !r->engine.pcuIdle||!r->engine.busMasterOff||!r->txStopVerified||!r->security)return false;
    const E::Bus bus{this,passiveRead32,keyCacheWrite32,passiveBusMaster,powerDelay};
    r->keyProgramming=true;uint32_t mute=0;
    bool ok=passiveRead32(this,0x8060,&mute)&&!Ath9k::AR9002RXPreflight::suspicious(mute)&&
        keyCacheWrite32(this,0x8060,(mute&0xffffU)|0xc7ff0000U);
    uint8_t groups=0;
    // Linux station GTK slots 0..3 use a zero MAC plus VALID; the
    // default key-id lookup selects them. PTK slot 4 matches the AP TA.
    for(unsigned i=0;i<=4;++i){const auto &key=i==4?r->security->ccmp.pairwise:r->security->ccmp.group[i];
        const bool done=key.installed?Ath9k::AR9287KeyCache::install(bus,i,key.bytes,i==4?r->station.config.bssid:nullptr):Ath9k::AR9287KeyCache::clear(bus,i);
        ok=done&&ok;if(i<4&&key.installed)groups|=uint8_t(1U<<i);}
    r->keyProgramming=false;auto &cache=r->hardwareKeys;
    cache.erasureRequired=true;cache.rxProgrammed=ok;cache.groupMask=groups;
    cache.programmed=ok&&r->security->ccmp.pairwise.installed;cache.generation=_resetGeneration;
    if(cache.programmed)AthSecurity::copy(cache.key,r->security->ccmp.pairwise.bytes,16);
    r->engine.hardwareDecrypt=ok&&(cache.programmed||groups);
    if(ok)++cache.installs;else{++cache.failures;cache.invalidate();}
    return ok;
}
bool Ath9kPCIDevice::finishHardwareKeyUpdate(){
    auto *r=_passiveRX;if(!r||!r->keyUpdateInProgress)return false;
    const bool ok=programHardwareRXKeys()&&recyclePassiveRX(false);
    r->keyUpdateInProgress=false;
    if(!ok){controlFailure("hardware-rx-key-transaction-failed");return false;}
    setProperty("Ath9kCCMPRXHardwareEnabled",r->engine.hardwareDecrypt);
    setProperty("Ath9kCCMPKeyEpoch",r->cryptoEpoch,64);return true;
}
bool Ath9kPCIDevice::prepareHardwareCCMP(){
    auto *r=_passiveRX;if(!r||!r->station.config.hardwareCCMP||!r->security||!r->security->ccmp.pairwise.installed)return true;
    auto &cache=r->hardwareKeys;const auto *key=r->security->ccmp.pairwise.bytes;
    const E::Bus bus{this,passiveRead32,keyCacheWrite32,passiveBusMaster,powerDelay};
    if(!T::idle(bus,r->txQueues))return false;
    r->keyProgramming=true;bool ok=true;
    if(!cache.programmed||cache.generation!=_resetGeneration||!AthSecurity::equal(cache.key,key,16)){
        cache.erasureRequired=true;
        ok=Ath9k::AR9287KeyCache::install(bus,4,key,r->station.config.bssid);
        if(ok){AthSecurity::copy(cache.key,key,16);cache.programmed=true;cache.generation=_resetGeneration;++cache.installs;}
    }
    uint32_t diag=0;
    // Only the joint RX key/ring transaction may enable hardware decryption.
    ok=ok&&passiveRead32(this,0x8048,&diag)&&!Ath9k::AR9002RXPreflight::suspicious(diag)&&
        (r->engine.hardwareDecrypt||bool(diag&0x10U))&&keyCacheWrite32(this,0x8048,diag&~8U);
    r->keyProgramming=false;
    if(!ok){++cache.failures;cache.invalidate();E::fail(r->engine,0x8880,"hardware-ccmp-program-failed");}
    return ok;
}

bool Ath9kPCIDevice::prepareStationAMSDU(){
    auto *r=_passiveRX;if(!r)return false;
    if(!r->station.config.amsduEnabled||!r->station.htActive||r->txCount<2||
       !r->txPlaintext[r->txHead]||r->txManagement[r->txHead]||r->txEAPOL[r->txHead])return true;
    const auto tid=r->queuedTID(r->txHead);
    // Staged ciphertext from an earlier shortened batch owns its PN/SSN.
    // Do not merge ahead of it or renumber it.
    for(unsigned j=1;j<r->txCount;++j){const auto i=(r->txHead+j)%R::txCapacity;
        if(!r->txManagement[i]&&!r->txEAPOL[i]&&r->queuedTID(i)==tid&&!r->txPlaintext[i])return true;}
    const uint8_t *frames[Ath9k::TXAMSDU::kMaximumFrames]={r->txFrames[r->txHead]};
    uint16_t lengths[Ath9k::TXAMSDU::kMaximumFrames]={r->txLengths[r->txHead]};
    unsigned merged=1;size_t bytes=0;
    for(unsigned count=2;count<=Ath9k::TXAMSDU::kMaximumFrames&&count<=r->txCount;++count){
        const auto i=(r->txHead+count-1)%R::txCapacity;
        if(r->txManagement[i]||r->txEAPOL[i]||!r->txPlaintext[i]||r->queuedTID(i)!=tid)break;
        frames[count-1]=r->txFrames[i];lengths[count-1]=r->txLengths[i];
        const auto n=Ath9k::TXAMSDU::build(frames,lengths,count,r->amsduScratch,sizeof(r->amsduScratch));
        if(!n||n-26>r->station.htPeer.maximumAMSDU)break;
        merged=count;bytes=n;
    }
    if(merged<2)return true;
    memcpy(r->txFrames[r->txHead],r->amsduScratch,bytes);r->txLengths[r->txHead]=uint16_t(bytes);
    const unsigned removed=merged-1,old=r->txCount;
    for(unsigned j=merged;j<old;++j){const auto from=(r->txHead+j)%R::txCapacity,to=(r->txHead+j-removed)%R::txCapacity;
        memcpy(r->txFrames[to],r->txFrames[from],r->txLengths[from]);r->txLengths[to]=r->txLengths[from];
        r->txManagement[to]=r->txManagement[from];r->txEAPOL[to]=r->txEAPOL[from];r->txAuthorizes[to]=r->txAuthorizes[from];
        r->txKeepalive[to]=r->txKeepalive[from];r->txPowerNull[to]=r->txPowerNull[from];
        r->txSoftwareRetries[to]=r->txSoftwareRetries[from];r->txPlaintext[to]=r->txPlaintext[from];r->txHardware[to]=r->txHardware[from];r->txExternalM4[to]=r->txExternalM4[from];}
    r->txCount-=removed;
    for(unsigned j=1;j<r->txCount;++j){const auto i=(r->txHead+j)%R::txCapacity;
        if(!r->txManagement[i]&&!r->txEAPOL[i]&&r->queuedTID(i)==tid){
            const auto sequence=W::le16(r->txFrames[i]+22)>>4;
            W::put16(r->txFrames[i]+22,uint16_t(((sequence+4096U-removed)&4095U)<<4));}}
    r->station.dataSequence[tid]=uint16_t((r->station.dataSequence[tid]+4096U-removed)&4095U);
    ++r->txAMSDUs;r->txAMSDUMSDUs+=merged;return true;
}

bool Ath9kPCIDevice::enqueueStationFrame(const uint8_t *p,size_t n,bool mgmt) {
    auto *r=_passiveRX;
    if(!r||!p||n<24||n>2048||r->txOutstanding()>=R::txCapacity)return false;
    const unsigned i=(r->txHead+r->txCount)%R::txCapacity;
    memcpy(r->txFrames[i],p,n);r->txLengths[i]=uint16_t(n);r->txManagement[i]=mgmt;
    r->txPowerNull[i]=Ath9k::PowerSave::Null::None;r->txPlaintext[i]=false;r->txHardware[i]=false;r->txExternalM4[i]=false;
    r->txEAPOL[i]=r->txAuthorizes[i]=r->txKeepalive[i]=false;r->txSoftwareRetries[i]=0;++r->txCount;if(r->txOutstanding()>r->txQueueHighWater)r->txQueueHighWater=r->txOutstanding();return true;
}

bool Ath9kPCIDevice::setStationACKPolicy(bool enabled){
    auto *r=_passiveRX;if(!r||!r->active)return false;
    const E::Bus rx{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    const uint32_t bits=enabled?0:E::kNoACKCTS;
    if(!E::rmw(rx,0x8048,E::kNoACKCTS,bits,r->engine)||
        !E::expect(rx,0x8048,bits,E::kNoACKCTS,r->engine))return false;
    r->engine.ackEnabled=enabled;return true;
}

bool Ath9kPCIDevice::enqueueStationControl(const uint8_t *p,size_t n){
    auto *r=_passiveRX;if(!r||!p||n<20||n>2048||r->txOutstanding()>=R::txCapacity)return false;
    if(r->security&&r->security->pmf.negotiated&&r->security->ccmp.pairwise.installed&&Ath9k::PMF::robust(p,n)){
        const auto protectedLength=Ath9k::PMF::encrypt(r->security->ccmp,p,n,r->security->transmitFrame,sizeof(r->security->transmitFrame));
        if(!protectedLength)return false;
        p=r->security->transmitFrame;n=protectedLength;
    }
    r->txHead=(r->txHead+R::txCapacity-1)%R::txCapacity;const auto i=r->txHead;
    memcpy(r->txFrames[i],p,n);r->txLengths[i]=uint16_t(n);r->txManagement[i]=true;
    r->txEAPOL[i]=r->txAuthorizes[i]=r->txKeepalive[i]=false;r->txPowerNull[i]=Ath9k::PowerSave::Null::None;r->txPlaintext[i]=false;r->txHardware[i]=false;r->txExternalM4[i]=false;r->txSoftwareRetries[i]=0;++r->txCount;return true;
}

bool Ath9kPCIDevice::harvestStationAggregate(uint64_t now){
    auto *r=_passiveRX;if(!r||!r->txAggregate||!r->txInFlight||r->txBatchCount<2||r->txBatchCount>R::txHardwareSlots){
        publishStationTXFailure("ht-aggregate-batch-state-invalid");return false;
    }
    const E::Bus bus{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    const unsigned last=r->txBatchCount-1;const uint64_t offset=last*R::txSlotStride;
    uint32_t done=0;
    if(r->txCommand->readBytes(offset+offsetof(T::Descriptor,status)+9*sizeof(uint32_t),&done,4)!=4||
        Ath9k::AR9002RXPreflight::suspicious(done)){publishStationTXFailure("ht-aggregate-status-read-failed",last);return false;}
    if(!(done&1U)||!T::idle(bus,r->txQueues)){
        if(now>=r->txStartedMs&&now-r->txStartedMs>=2000){++r->txTimeouts;
            if(!stopStationTX(false)){requestRuntimeRecovery("ht-aggregate-completion-timeout");return false;}
            r->txBlocked=false;
        }
        return true;
    }
    OSSynchronizeIO();
    if(r->txCommand->readBytes(offset,&r->txSnapshot,sizeof(r->txSnapshot))!=sizeof(r->txSnapshot)){
        publishStationTXFailure("ht-aggregate-image-read-failed",last);return false;}
    OSSynchronizeIO();const auto completion=T::complete(r->txSnapshot);const auto plan=r->txSlots[0].rates;
    r->htLastCompletion=r->txSnapshot;r->htLastCompletionValid=true;
    r->htLastCompletionSlot=uint8_t(last);r->htLastPlanUsed=plan.used;r->htLastCompletionGeneration=_resetGeneration;
    if(!completion.done||completion.corrupt||!plan.used||plan.used>4){
        ++r->htTXFeedbackDiscarded;
        publishStationTXFailure(completion.corrupt?"ht-aggregate-completion-poison":
            !completion.done?"ht-aggregate-completion-lost-done":"ht-aggregate-rate-plan-invalid",last);return false;
    }
    if(completion.rateIndex>=plan.used){
        ++r->htTXInvalidFinalSeries;++r->htTXFeedbackDiscarded;
        publishStationTXFailure("ht-aggregate-final-series-invalid",last);
        // DONE and QCU idle are known, but this status cannot index the rate
        // plan or acknowledge data. Use only the owner's bounded, proven
        // RX/TX/PCU reset path; never clamp the index or fake a completion.
        requestRuntimeRecovery("ht-aggregate-final-series-invalid");return false;
    }
    // Linux ath_tx_complete_aggr: only a BA carries a meaningful TID.
    // Hardware may occasionally report another TID. Discard that bitmap
    // and retry the original ciphertext; do not stop the radio or train RF
    // probabilities from another stream's acknowledgement.
    const bool wrongTID=completion.baPresent&&completion.tid!=r->txSlots[0].tid;
    if(wrongTID){++r->htTXWrongTID;++r->htTXFeedbackDiscarded;}
    if(!completion.baPresent&&completion.tid)++r->htTXNoBATIDIgnored;
    static_assert(R::txHardwareSlots<=32,"completion mask");
    uint64_t ackMask=0;
    // Require TX success before interpreting even a partial bitmap.
    if(completion.acked&&!completion.errors&&completion.baPresent&&!wrongTID)for(unsigned i=0;i<r->txBatchCount;++i)
        if(Ath9k::AMPDU::acknowledged(r->txSlots[i].sequence,completion.sequence,completion.bitmap))ackMask|=uint64_t(1)<<i;
    if(!completion.baPresent)++r->htTXNoBA;
    if(ackMask!=((uint64_t(1)<<r->txBatchCount)-1U))++r->htTXPartialBA;
    // Copy retries from the actual DMA backing only after the last DONE and
    // idle proof. Preserve the ciphertext, PN and sequence; change Retry only
    // (masked out of CCMP AAD), never encrypt the same packet again.
    for(unsigned pos=r->txBatchCount;pos;--pos){const unsigned slot=pos-1;const auto &meta=r->txSlots[slot];
        if(ackMask&(1U<<slot))continue;
        if(_control&&_control->cancel)continue;
        if(meta.softwareRetries>=2){r->txBAProgressMask|=uint16_t(1U<<meta.tid);
            if(!meta.tid)r->txBAProgressPending=true;
            continue;}
        if(r->txCount>=R::txCapacity){publishStationTXFailure("ht-aggregate-retry-queue-full",last);return false;}
        const auto next=(r->txHead+R::txCapacity-1)%R::txCapacity;auto *frame=r->txFrames[next];
        const uint64_t at=slot*R::txSlotStride+2048;
        if(r->txCommand->readBytes(at,frame,26)!=26||
            r->txCommand->readBytes(at+28,frame+26,meta.length-26)!=UInt64(meta.length-26)){
            publishStationTXFailure("ht-aggregate-retry-read-failed",last);return false;
        }
        frame[1]|=8U;r->txHead=next;r->txLengths[next]=meta.length;r->txManagement[next]=false;
        r->txEAPOL[next]=r->txAuthorizes[next]=r->txKeepalive[next]=false;r->txSoftwareRetries[next]=uint8_t(meta.softwareRetries+1);
        r->txPowerNull[next]=Ath9k::PowerSave::Null::None;r->txPlaintext[next]=false;r->txHardware[next]=meta.hardwareCCMP;r->txExternalM4[next]=false;
        ++r->txCount;++r->htTXRetried;
    }
    unsigned retries=completion.retries;for(unsigned j=0;j<completion.rateIndex;++j)retries+=plan.series[j].tries;
    r->scheduler.charge(r->activeTXQueue,r->txSlots[0].image.control,completion.rateIndex,completion.retries);
    T::observeUnderrun(r->txFIFO,completion); // Once per aggregate completion, not per MPDU.
    ++r->txStatusCompletions;++r->txStatusFinalSeries[completion.rateIndex];r->txStatusRetryEstimate+=retries;
    r->lastDataFinalRate=plan.series[completion.rateIndex].rate;r->dataFinalRateValid=true;
    if(r->stationLink&&ackMask){
        const auto kbps=txFrameRateKbps(r->txSlots[0].image,r->lastDataFinalRate,completion.rateIndex);
        if(kbps)r->linkTXRateKbps=kbps;
    }
    r->txDataFinalMCS[r->lastDataFinalRate&15U]+=r->txBatchCount;
    for(unsigned i=0;i<r->txBatchCount;++i){const auto &meta=r->txSlots[i];const bool ack=(ackMask&(1U<<i))!=0;
        ++r->txBatchDone;++r->txCompleted;++r->txACCompleted[r->activeTXQueue];if(ack){++r->txACKed;r->blockAck.transmit(meta.tid).lastActivity=now;
            r->powerSave.activity(now);r->nextKeepaliveMs=now+30000;}else ++r->txFailed;
        auto &sizeTraffic=r->txSizeTraffic[0][meta.length<=256?0:meta.length<=1024?1:2];
        if(ack){++sizeTraffic.successes;sizeTraffic.bytes+=meta.length;}else ++sizeTraffic.failedPackets;
        if(completion.errors&~2U)++sizeTraffic.transportErrors;
        ++r->txFinalSeries[completion.rateIndex];r->txRetryEstimate+=retries;r->lastFinalRate=plan.series[completion.rateIndex].rate;
        for(unsigned j=0;j<=completion.rateIndex;++j){auto &traffic=r->txHTTraffic[plan.series[j].rate&15U];
            if(completion.errors&~2U){++traffic.transportErrors;continue;}
            if(wrongTID)continue;
            unsigned attempts=j<completion.rateIndex?plan.series[j].tries:unsigned(completion.retries)+1;
            if(attempts>plan.series[j].tries)attempts=plan.series[j].tries;
            traffic.attempts+=attempts;sizeTraffic.attempts+=attempts;if(j==completion.rateIndex){if(ack){++traffic.successes;traffic.bytes+=meta.length;}else ++traffic.failedPackets;}
        }
        if(!wrongTID&&!(completion.errors&~2U)){auto feedback=plan;feedback.length=meta.length;
            if(!r->htRateControl.feedback(feedback,completion.rateIndex,ack,completion.retries,now)){
                publishStationTXFailure("ht-aggregate-rate-feedback-invalid",last);return false;}}
    }
    if(now>=r->txBatchLaunchedMs){r->txLastBatchElapsedMs=now-r->txBatchLaunchedMs;
        if(r->txLastBatchElapsedMs>r->txMaxBatchElapsedMs)r->txMaxBatchElapsedMs=r->txLastBatchElapsedMs;}
    recordStationTXBatchCompletion();
    r->txInFlight=r->txAggregate=false;r->txStopVerified=true;r->txBatchCount=r->txBatchDone=0;
    if(_networkSink.writable)_networkSink.writable(_networkSink.context);
    return true;
}

bool Ath9kPCIDevice::stopStationTX(bool quarantine) {
    auto *r=_passiveRX;if(!r)return true;
    cancelStationTXTimer();if(!r->txMapped)return true;
    r->txBlocked=true;
    const E::Bus tx{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    T::StopReport report;
    const bool stopped=T::stop(tx,&report,r->txQueues);r->txStopVerified=stopped;
    r->latestTXStopReport=report; // Recovery eligibility must never use a historical failure.
    // Preserve the first failed proof across cleanup retries.
    if(!r->txStopReport.failedOffset)r->txStopReport=report;
    if(report.quietAttempted)++r->txAbortAttempts;
    if(report.quietSucceeded)++r->txAbortSucceeded;
    if(!stopped){++r->txStopFailures;publishStationTXFailure("tx-stop-unverified");
        if(quarantine)r->retainedForSafety=true;
        return false;
    }
    discardStationTXBatch();
    return true;
}

void Ath9kPCIDevice::discardStationTXBatch(){
    auto *r=_passiveRX;if(!r)return;
    if(r->txInFlight)r->txFailed+=r->txBatchCount>r->txBatchDone?r->txBatchCount-r->txBatchDone:1;
    r->txInFlight=false;r->txAggregate=false;r->txBatchCount=r->txBatchDone=0;
}

bool Ath9kPCIDevice::serviceStationTX(uint64_t now,bool submit,unsigned source) {
    auto *r=_passiveRX;if(!r||!r->active||!r->stationRequested)return true;
    if(r->txServicing)return true;
    // Do not send M4 or a GTK acknowledgement ahead of the ring transaction.
    if(r->nativeKeyPending)return true;
    WorkDuration duration{workClockUs(),r->txServiceMaxUs};
    r->txServicing=true;
    struct Guard {bool &busy;~Guard(){busy=false;}} guard{r->txServicing};
    struct SourceGuard {R &r;unsigned source;uint64_t mpdus,statuses;
        ~SourceGuard(){r.txMPDUCompletionsBySource[source]+=r.txCompleted-mpdus;
            r.txStatusCompletionsBySource[source]+=r.txStatusCompletions-statuses;}
    } origin{*r,source<4?source:0,r->txCompleted,r->txStatusCompletions};
    const auto failTX=[this](const char *reason,unsigned slot=~0U){
        publishStationTXFailure(reason,slot);
        return false;
    };
    const E::Bus tx{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    if(_boardCalibration.rfSilent&1U){
        uint32_t pins=0;if(!E::read(tx,0x4048,pins))return failTX("rfkill-state-read-failed");
        const unsigned gpio=(_boardCalibration.rfSilent&0x1cU)>>2;
        const bool blocked=bool((pins>>(11U+gpio))&1U)==bool(_boardCalibration.rfSilent&2U);
        if(blocked){
            if(!r->rfKillBlocked){
                r->rfKillBlocked=true;
                // RF-kill inhibits autonomous PCU responses as well as QCU
                // traffic. Keep receive-only diagnostics available.
                if(!setStationACKPolicy(false))return failTX("rfkill-ack-disable-failed");
                if(!stopStationTX(false)){requestRuntimeRecovery("rfkill-tx-stop-failed");return false;}
                r->txCount=0;r->station.lost(now,4);stationLinkUpdate();
            }
            return true;
        }
        if(r->rfKillBlocked){
            if(!r->txStopVerified||!T::idle(tx,r->txQueues))return failTX("rfkill-tx-idle-unverified");
            if(!setStationACKPolicy(_networkEnabled&&_iqIntegratedReport.iqValid&&r->stationConfigured))
                return failTX("rfkill-ack-restore-failed");
            r->rfKillBlocked=false;r->txBlocked=false;if(_networkEnabled)r->station.enable();
        }
    }
    if(r->txInFlight&&r->txAggregate&&!harvestStationAggregate(now))return false;
    if(r->txInFlight&&!r->txAggregate){
        if(!r->txBatchCount||r->txBatchCount>R::txHardwareSlots||r->txBatchDone>=r->txBatchCount){
            publishStationTXFailure("tx-batch-state-invalid");return false;
        }
        unsigned harvested=0;
        while(r->txBatchDone<r->txBatchCount){
            const unsigned slot=r->txBatchDone;const auto &meta=r->txSlots[slot];
            uint32_t done=0;const uint64_t offset=slot*R::txSlotStride;
            const uint64_t statusOffset=offset+offsetof(T::Descriptor,status)+9*sizeof(uint32_t);
            if(r->txCommand->readBytes(statusOffset,&done,sizeof(done))!=sizeof(done)){
                publishStationTXFailure("tx-status-read-short",slot);return false;
            }
            if(Ath9k::AR9002RXPreflight::suspicious(done)){
                publishStationTXFailure("tx-status-poison",slot);return false;
            }
            if(!(done&1U))break;
            // Observe DONE before copying the full completion from the
            // actual IODMACommand backing, including indirect TX mappings.
            OSSynchronizeIO();
            if(r->txCommand->readBytes(offset,&r->txSnapshot,sizeof(r->txSnapshot))!=sizeof(r->txSnapshot)){
                publishStationTXFailure("tx-completion-read-short",slot);return false;
            }
            OSSynchronizeIO();const auto c=T::complete(r->txSnapshot);
            if(!c.done||c.corrupt||(c.rateIndex&&(!meta.rates.used||c.rateIndex>=meta.rates.used))){
                publishStationTXFailure("tx-status-invalid",slot);return false;
            }
            // A completed tail can still be owned by the QCU. Retire it
            // only once the last published chain is physically idle.
            if(slot+1==r->txBatchCount&&!T::idle(tx,r->txQueues))break;
            ++r->txBatchDone;++harvested;++r->txCompleted;++r->txACCompleted[r->activeTXQueue];r->txStartedMs=now;
            if(c.acked)++r->txACKed;else{++r->txFailed;
                if(!meta.management&&!meta.eapol&&r->blockAck.transmit(meta.tid).active&&Ath9k::HT20::rate(meta.primaryRate)){
                    r->txBAProgressMask|=uint16_t(1U<<meta.tid);if(!meta.tid)r->txBAProgressPending=true;}}
            ++r->txFinalSeries[c.rateIndex];unsigned retries=c.retries;
            for(unsigned i=0;i<c.rateIndex;++i)retries+=meta.rates.series[i].tries;
            r->txRetryEstimate+=retries;
            r->lastFinalRate=meta.rates.used?meta.rates.series[c.rateIndex].rate:meta.primaryRate;
            T::observeUnderrun(r->txFIFO,c);
            ++r->txStatusCompletions;++r->txStatusFinalSeries[c.rateIndex];r->txStatusRetryEstimate+=retries;
            if(!meta.management&&!meta.eapol){
                r->scheduler.charge(r->activeTXQueue,meta.image.control,c.rateIndex,c.retries);
                r->lastDataFinalRate=r->lastFinalRate;r->dataFinalRateValid=true;
                if(Ath9k::HT20::rate(r->lastFinalRate))++r->txDataFinalMCS[r->lastFinalRate&15U];
                if(r->stationLink&&c.acked&&!c.errors&&!(meta.image.control[1]&T::kNoACK)){
                    const auto kbps=txFrameRateKbps(meta.image,r->lastFinalRate,c.rateIndex);
                    if(kbps)r->linkTXRateKbps=kbps;
                }
            }
            const unsigned frameClass=meta.management?2:meta.eapol?1:0;
            const unsigned macLength=meta.length?meta.length:meta.image.control[1]&4095U;
            auto &sizeTraffic=r->txSizeTraffic[frameClass][macLength<=256?0:macLength<=1024?1:2];
            if(c.acked){++sizeTraffic.successes;sizeTraffic.bytes+=macLength;}else ++sizeTraffic.failedPackets;
            if(c.errors&~2U)++sizeTraffic.transportErrors;
            for(unsigned j=0;j<=c.rateIndex;++j){
                const uint8_t code=meta.rates.used?meta.rates.series[j].rate:meta.primaryRate;
                const int index=LRC::index(code);if(index<0&&!Ath9k::HT20::rate(code))continue;
                auto &traffic=Ath9k::HT20::rate(code)?r->txHTTraffic[code&15U]:r->txRateTraffic[frameClass][index];
                if(c.errors&~2U){++traffic.transportErrors;continue;}
                const unsigned ceiling=meta.rates.used?meta.rates.series[j].tries:((meta.image.control[2]>>16)&15U);
                unsigned attempts=j<c.rateIndex?ceiling:unsigned(c.retries)+1U;if(attempts>ceiling)attempts=ceiling;
                traffic.attempts+=attempts;sizeTraffic.attempts+=attempts;
                if(j==c.rateIndex){if(c.acked){++traffic.successes;traffic.bytes+=macLength;}else ++traffic.failedPackets;}
            }
            if(!meta.management&&!meta.eapol){
                if(meta.rates.used){
                    const bool ht=Ath9k::HT20::rate(meta.rates.series[0].rate);
                    const bool feedback=(c.errors&~2U)?true:ht?r->htRateControl.feedback(meta.rates,c.rateIndex,c.acked,c.retries,now):
                        r->rateControl.feedback(meta.rates,c.rateIndex,c.acked,c.retries,now);
                    if(!(c.errors&~2U)&&!feedback){
                        publishStationTXFailure("tx-rate-feedback-invalid",slot);return false;
                    }
                    r->station.dataRate=LRC::codes[r->rateControl.best];
                }else r->station.rateFeedback(c.acked,c.retries);
            }
            if(meta.apProbe){
                if(c.acked)++r->station.probeACKed;
                else ++r->station.probeWithoutACK;
            }
            if(c.acked){
                if(meta.keepalive)++r->keepaliveACKed;
                r->nextKeepaliveMs=now+30000;
                if(!meta.management&&!meta.eapol){r->powerSave.activity(now);r->blockAck.transmit(meta.tid).lastActivity=now;}
            }
            if(meta.powerNull!=Ath9k::PowerSave::Null::None){
                if(meta.powerNull==Ath9k::PowerSave::Null::ScanEnter||meta.powerNull==Ath9k::PowerSave::Null::ScanExit)
                    backgroundTXComplete(meta.powerNull==Ath9k::PowerSave::Null::ScanEnter,c.acked);
                else r->powerSave.completed(meta.powerNull,c.acked,now);
                if(r->powerSave.phase==Ath9k::PowerSave::Phase::Awake&&!wakeStationRadio())
                    return failTX("tx-completion-radio-wake-failed",slot);
            }
            if(meta.disconnect)finishDisconnectTX(c.acked?"acked":"no-ack");
            auto *advanced=_advanced;
            if(meta.management&&advanced&&advanced->active&&meta.length<=sizeof(r->externalFrame)&&
               (!meta.saeTransaction||meta.saeAssociation==advanced->association)){
                const uint8_t *frame=r->externalFrame;
                if(meta.saeTransaction){
                    // The hardware owns the completion. Keep the frame image
                    // from the matching submission, even after an SME retry.
                    frame=r->saeTXFrame;
                    if(meta.length>sizeof(r->saeTXFrame)||saeTransaction(frame,meta.length)!=meta.saeTransaction||
                       (W::le16(frame+22)>>4)!=meta.sequence){
                        publishStationTXFailure("tx-sae-completion-mismatch",slot);return false;
                    }
                    auto &stats=advanced->saeTX[meta.saeTransaction-1];
                    if(c.acked)++stats.acked;else ++stats.noACK;
                }else if(r->txCommand->readBytes(offset+2048,r->externalFrame,meta.length)!=meta.length){
                    publishStationTXFailure("tx-management-payload-read-short",slot);return false;
                }
                advancedEvent(Ath9kEventTXStatus,frame,meta.length,0,c.acked?1:0,meta.saeCookie);
            }
            if(meta.externalM4&&c.acked&&_advanced&&_advanced->active&&meta.externalM4==_advanced->m4Cookie&&r->security&&r->security->external){
                _advanced->m4Acknowledged=true;
                r->security->authorized=_advanced->authorizeRequested&&r->security->ccmp.pairwise.installed&&
                    (!r->security->pmf.negotiated||r->security->pmf.keys[0].installed||r->security->pmf.keys[1].installed);stationLinkUpdate();}
            if(meta.eapol&&meta.authorizes&&r->security&&r->security->waitingM4ACK&&c.acked){
                r->security->waitingM4ACK=false;r->security->authorized=true;++r->wpa2Authorizations;
                setProperty("Ath9kStationSecurityStatus","authorized");stationLinkUpdate();
            }
        }
        if(r->txBatchDone==r->txBatchCount){
            if(now>=r->txBatchLaunchedMs){
                r->txLastBatchElapsedMs=now-r->txBatchLaunchedMs;
                if(r->txLastBatchElapsedMs>r->txMaxBatchElapsedMs)r->txMaxBatchElapsedMs=r->txLastBatchElapsedMs;
            }
            recordStationTXBatchCompletion();
            r->txInFlight=false;r->txStopVerified=true;r->txBatchDone=r->txBatchCount=0;
        }
        if(harvested&&_networkSink.writable)_networkSink.writable(_networkSink.context);
        if(r->txInFlight&&now>=r->txStartedMs&&now-r->txStartedMs>=2000){
            publishStationTXFailure("tx-completion-timeout");++r->txTimeouts;
            if(!stopStationTX(false)){
                requestRuntimeRecovery("runtime-tx-completion-timeout");return false;
            }
            r->txBlocked=false;
        }
    }
    if(!r->txInFlight&&r->txFIFO.pending&&r->active&&r->lease&&!r->txBlocked&&
        !_passivePowerBlocked&&!_recoveryUncertain){
        if(!T::configureFIFO(tx,r->txFIFO,r->txQueues)){publishStationTXFailure("tx-fifo-trigger-update-failed");return false;}
    }
    const bool disconnecting=_control&&_control->disconnectTXPending;
    if(!submit||!r->active||!r->lease||_passivePowerBlocked||_recoveryUncertain||
        (_advanced&&_advanced->background&&_advanced->background->phase==Ath9kBackgroundState::ChannelSwitch)||
        (_control&&_control->owned&&_control->cancel&&!disconnecting)||
        r->txBlocked||r->adcDC.pending||!r->stationConfigured||!_networkEnabled)
        return armStationTXTimer();
    const auto liveTail=[&](){
        uint32_t enabled=0,current=0,link=0,done=0;
        const unsigned tail=r->txBatchCount-1;
        const uint64_t offset=tail*R::txSlotStride;
        if(!E::read(tx,0x0840,enabled)||(enabled&r->txQueues)!=(1U<<r->activeTXQueue)||
           !E::read(tx,0x0800+4*r->activeTXQueue,current)||
           r->txCommand->readBytes(offset+offsetof(T::Descriptor,link),&link,sizeof(link))!=sizeof(link)||
           r->txCommand->readBytes(offset+offsetof(T::Descriptor,status)+9*sizeof(uint32_t),&done,sizeof(done))!=sizeof(done)||
           link||done)return false;
        for(unsigned i=r->txBatchDone;i<tail;++i)if(current==r->txDescriptorDMAs[i])return true;
        return false;
    };
    bool append=false;
    if(r->txLiveChaining&&r->txInFlight&&!r->txAggregate&&r->txCount&&
       !disconnecting&&!r->txFIFO.pending&&r->txBatchCount<r->txBatchLimit&&r->txBatchCount-r->txBatchDone>1&&
       r->stationLink&&r->station.phase==W::Phase::Associated&&!r->station.pendingProbe&&
       !r->station.config.powerSave&&!r->station.config.hardwareCCMP&&!r->station.config.amsduEnabled&&
       !r->txBAProgressMask&&!r->txBAProgressPending&&!(_advanced&&_advanced->background)&&
       !(_control&&_control->csaPending)&&(!r->security||(r->security->authorized&&!r->security->pairRekey))){
        const auto &tail=r->txSlots[r->txBatchCount-1];
        append=!tail.management&&!tail.eapol&&!r->blockAck.transmit(tail.tid).active&&
            r->queuedAC(r->txHead)==r->activeTXQueue&&r->queuedTID(r->txHead)==tail.tid;
        for(unsigned i=0;append&&i<r->txCount;++i){
            const auto slot=(r->txHead+i)%R::txCapacity;
            append=!r->txManagement[slot]&&!r->txEAPOL[slot]&&!r->txKeepalive[slot];
        }
        append=append&&(!r->station.htActive||r->htRuntimeConfigured)&&liveTail();
    }
    if(r->txInFlight&&!append)return armStationTXTimer();
    bool apProbe=false;
    if(!disconnecting&&!append){
        if(r->station.peerTimedOut(now))publishStationPeerLoss(now);
        r->station.tick(now);r->rateControl.shortPreamble=r->station.shortPreamble();stationLinkUpdate();
        bool ofdm=false;
        for(unsigned i=0;i<r->station.rateCount;++i){const uint8_t rate=r->station.rates[i]&127U;
            if(rate!=2&&rate!=4&&rate!=11&&rate!=22)ofdm=true;}
        const uint8_t slot=(r->station.capability&0x400U)?9:20,cw=ofdm?15:31;
        if(r->programmedSlot!=slot||r->programmedCWMin!=cw){
            if(!T::timing(tx,_iqIntegratedReport.macClockMHz,slot==9,ofdm,r->txQueues)){
                publishStationTXFailure("bss-timing-failed");return false;}
            r->programmedSlot=slot;r->programmedCWMin=cw;
            r->programmedBEcwMin=r->programmedBEcwMax=0;r->programmedBEaifs=0;
            r->edcaValid[0]=false;
        }
        if(r->station.htActive){
            const auto &peer=r->station.htPeer;
            if(!r->htRuntimeConfigured){
                if(!r->htRateControl.configure(peer.rxMCS&(_boardCalibration.txMask==1?0xffU:0xffffU),r->station.txWide()?peer.shortGI40:peer.shortGI,
                                               r->station.txWide(),peer.shortGI))
                    return failTX("ht-rate-control-configure-failed");
                r->htRuntimeConfigured=true;
            }
        }
        if(r->station.qosActive()){
            const auto &peer=r->station.htPeer;
            if(!r->wmmConfigured){if(!T::configureWMM(tx))return failTX("tx-wmm-queue-configure-failed");r->txQueues=15;r->wmmConfigured=true;
                for(auto &valid:r->edcaValid)valid=false;}
            for(unsigned q=0;q<4;++q){auto wanted=peer.ac[q];
                if(!q){wanted.cwMin=peer.cwMin;wanted.cwMax=peer.cwMax;wanted.aifs=peer.aifs;}
                const auto &old=r->programmedAC[q];
                if(!r->edcaValid[q]||old.cwMin!=wanted.cwMin||old.cwMax!=wanted.cwMax||old.aifs!=wanted.aifs||old.txop!=wanted.txop){
                    if(!T::edca(tx,wanted.cwMin,wanted.cwMax,wanted.aifs,q,wanted.txop,r->txQueues))
                        return failTX("tx-edca-configure-failed");
                    r->programmedAC[q]=wanted;r->edcaValid[q]=true;}
            }
            r->programmedBEcwMin=peer.cwMin;r->programmedBEcwMax=peer.cwMax;r->programmedBEaifs=peer.aifs;
        }
        const uint16_t filter=r->station.htActive?0x417:0x17;
        if(r->programmedRXFilter!=filter){const E::Bus rx{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
            if(!E::write(rx,0x803c,filter,r->engine)||!E::expect(rx,0x803c,filter,0xffffffffU,r->engine))
                return failTX("station-rx-filter-configure-failed");
            r->programmedRXFilter=filter;
        }
        if(r->security&&!r->security->external){auto &sec=*r->security;
            if(!sec.begun&&r->station.phase==W::Phase::Authenticating){
                if(r->station.groupCipher==AthSecurity::GroupCipher::TKIP&&now<_tkipBlockedUntil){
                    r->station.lost(now,14);r->station.deadline=_tkipBlockedUntil;
                    r->txCount=0;stationLinkUpdate();return armStationTXTimer();
                }
                uint8_t nonce[32];
                const bool ready=Ath9kKernelCrypto::random(nonce,sizeof(nonce))&&sec.supplicant.begin(sec.pmk,nonce,
                    r->station.config.mac,r->station.config.bssid,r->station.rsn,r->station.rsnLength,r->station.config.allowTKIPGroup);
                AthSecurity::wipe(nonce,sizeof(nonce));if(!ready)return failTX("station-wpa2-start-failed");
                sec.begun=true;sec.deadline=now+15000;
                setProperty("Ath9kStationSecurityStatus","handshake-in-progress");
            }
            if(sec.pairRekey&&now>=sec.deadline){sec.supplicant.cancelPairwiseAttempt();sec.pairRekey=false;
                if(_networkSink.writable)_networkSink.writable(_networkSink.context);}
            if(sec.begun&&!sec.authorized&&now>=sec.deadline){sec.reset();r->station.lost(now,15);stationLinkUpdate();return true;}
        }
        if(!serviceStationPowerSave(now)){requestRuntimeRecovery("station-power-transition-failed");return false;}
        const auto nextDataSequence=[&](unsigned tid)->uint16_t{
            for(unsigned j=0;j<r->txCount;++j){const auto i=(r->txHead+j)%R::txCapacity;
                if(!r->txManagement[i]&&!r->txEAPOL[i]&&r->queuedTID(i)==tid)return W::le16(r->txFrames[i]+22)>>4;}
            return r->station.dataSequence[tid]&4095U;
        };
        if(r->station.htActive&&r->stationLink){
            for(unsigned tid=0;tid<16;++tid){
                (void)r->blockAck.waiting(now,tid);
                const auto &t=r->blockAck.transmit(tid);const auto &rx=r->blockAck.rx[tid];
                const unsigned count=unsigned(t.active&&Ath9k::BlockAck::State::inactive(now,t.lastActivity,t.timeoutTU))+
                    unsigned(rx.active&&Ath9k::BlockAck::State::inactive(now,rx.lastActivity,rx.timeoutTU));
                if(!count||r->txOutstanding()+count>R::txCapacity)continue;
                const auto expired=r->blockAck.expire(now,tid);
                for(unsigned direction=0;direction<2;++direction)if(expired&(1U<<direction)){
                    const auto h=r->station.header(r->managementScratch,sizeof(r->managementScratch),0xd0);
                    Ath9k::BlockAck::State::deletion(r->managementScratch+h,tid,direction==0);
                    if(!enqueueStationControl(r->managementScratch,h+6))return failTX("tx-delba-queue-failed");
                    if(direction)r->reorder.stop(tid);
                }
            }
            if(r->txBAProgressPending)r->txBAProgressMask|=1U;
            if(r->txBAProgressMask){unsigned tid=0;while(!(r->txBAProgressMask&(1U<<tid)))++tid;
                auto *frame=r->managementScratch;bzero(frame,20);frame[0]=0x84;
                memcpy(frame+4,r->station.config.bssid,6);memcpy(frame+10,r->station.config.mac,6);
                W::put16(frame+16,uint16_t(4U|(tid<<12)));const uint16_t next=nextDataSequence(tid);
                W::put16(frame+18,uint16_t(next<<4));
                if(!enqueueStationControl(frame,20))return failTX("tx-bar-queue-failed");
                r->txBAProgressMask&=uint16_t(~(1U<<tid));r->txBAProgressPending=(r->txBAProgressMask&1U)!=0;
            }
            for(unsigned tid=0;tid<16;++tid){bool queued=!tid;
                for(unsigned j=0;!queued&&j<r->txCount;++j){const auto i=(r->txHead+j)%R::txCapacity;
                    queued=!r->txManagement[i]&&!r->txEAPOL[i]&&r->queuedTID(i)==tid;}
                if(!queued)continue;
                auto &agreement=r->blockAck.transmit(tid);
                if(agreement.active||agreement.disabled||now<agreement.retryAfter)continue;
                (void)r->blockAck.waiting(now,tid);
                if(!agreement.pending&&!agreement.disabled){
                    if(r->txOutstanding()>=R::txCapacity)break;
                    const uint16_t sequence=nextDataSequence(tid);
                    const auto length=r->blockAck.request(r->baScratch,sequence,now,tid);
                    const auto header=r->station.header(r->managementScratch,sizeof(r->managementScratch),0xd0);
                    memcpy(r->managementScratch+header,r->baScratch,length);
                    if(!length||!enqueueStationControl(r->managementScratch,header+length))
                        return failTX("tx-addba-queue-failed");
                    break; // One new negotiation per workloop service, bounded queue.
                }
                // Preserve the negotiated SSN while waiting. Management and
                // EAPOL remain eligible; accepted data stays bounded in software.
            }
        }
        if(r->station.pendingProbe&&r->stationLink&&r->txOutstanding()<R::txCapacity&&
           !(_advanced&&_advanced->background)){
            // Keep existing management/EAPOL ordering. Data backpressure
            // reserves room for control traffic when this batch is idle.
            bool controlQueued=false;
            for(unsigned j=0;j<r->txCount&&!controlQueued;++j){
                const auto i=(r->txHead+j)%R::txCapacity;
                controlQueued=r->txManagement[i]||r->txEAPOL[i];
            }
            if(!controlQueued){
                const auto n=r->station.buildAPProbe(r->managementScratch,sizeof(r->managementScratch));
                if(n){
                    if(!enqueueStationControl(r->managementScratch,n))return failTX("tx-ap-probe-queue-failed");
                    apProbe=true;
                }
            }
        }
        if(!r->txCount){
            const size_t n=r->station.nextManagement(r->managementScratch,sizeof(r->managementScratch),now,false);
            if(n){W::put16(r->managementScratch+2,Ath9k::LegacyTXPolicy::ackDuration(r->station.rates,r->station.rateCount,r->station.txRate,r->station.shortPreamble()));
                if(!enqueueStationFrame(r->managementScratch,n,true))return failTX("tx-station-management-queue-failed");}
        }
        if(!r->txCount&&r->stationLink&&r->nextKeepaliveMs&&now>=r->nextKeepaliveMs){
            // Null data is an unprotected liveness frame as in mac80211. It
            // carries no Ethernet payload, does not consume CCMP PN and cannot
            // authorize the controlled port. Regulatory/IQ/quiet gates above apply.
            const auto n=r->station.header(r->managementScratch,sizeof(r->managementScratch),0x0148);
            if(!n||!enqueueStationControl(r->managementScratch,n))return failTX("tx-keepalive-queue-failed");
            r->txKeepalive[r->txHead]=true;++r->keepaliveSent;r->nextKeepaliveMs=now+30000;
        }
    }
    if(!r->txCount)return armStationTXTimer();
    if(disconnecting&&(r->txCount!=1||!r->txManagement[r->txHead]||r->txFrames[r->txHead][0]!=0xc0)){
        finishDisconnectTX("queue-invalid");
        r->txCount=0;
        return armStationTXTimer();
    }
    auto *advanced=_advanced;
    uint8_t transaction=0;
    while(r->txCount&&!append){
        if(!r->scheduleTX())return armStationTXTimer();
        const auto i=r->txHead;
        const auto length=r->txLengths[i];
        transaction=r->station.config.externalMLME&&r->txManagement[i]?saeTransaction(r->txFrames[i],length):0;
        if(!transaction)break;
        // Only the latest queued SAE request may start a new batch. An older
        // Commit/Confirm can still sit behind it in the management queue.
        if(advanced&&advanced->active&&!advanced->readyPending&&r->station.phase==W::Phase::Authenticating&&
           length==advanced->authLength&&W::equal(r->txFrames[i]+4,advanced->authFrame+4,length-4))break;
        if(advanced)++advanced->saeSuperseded;
        r->txHead=(r->txHead+1)%R::txCapacity;
        --r->txCount;
    }
    if(!r->txCount)return armStationTXTimer();
    if(!append){
        if(!T::idle(tx,r->txQueues))return failTX("tx-queue-idle-unverified");
        if(!prepareHardwareCCMP())return failTX("tx-hardware-ccmp-program-failed");
        if(!prepareStationAMSDU())return failTX("tx-amsdu-prepare-failed");
    }
    const unsigned firstSlot=append?r->txBatchCount:0;
    unsigned frames=1;
    if(!r->txManagement[r->txHead]&&!r->txEAPOL[r->txHead]){
        while(!r->queuedAMSDU(r->txHead)&&firstSlot+frames<r->txBatchLimit&&frames<r->txCount){
            const auto i=(r->txHead+frames)%R::txCapacity;
            if(r->txManagement[i]||r->txEAPOL[i]||r->queuedAMSDU(i))break;
            if(r->queuedAC(i)!=r->activeTXQueue||r->queuedTID(i)!=r->queuedTID(r->txHead))break;
            ++frames;
        }
    }
    // Deferred plaintext belongs to this key/association and is encrypted
    // in scheduling order. Retries remain ciphertext and never get a new PN.
    for(unsigned slot=0;slot<frames;++slot){const auto i=(r->txHead+slot)%R::txCapacity;
        if(!r->txPlaintext[i])continue;
        if(r->security){const auto begin=workClockUs();++r->ccmpEncryptCalls;
            const bool hardware=r->station.config.hardwareCCMP;
            const auto n=hardware?Ath9k::CCMP::hardwareFrame(r->security->ccmp,r->txFrames[i],r->txLengths[i],
                r->security->transmitFrame,sizeof(r->security->transmitFrame)):
                Ath9k::CCMP::encrypt(r->security->ccmp,r->txFrames[i],r->txLengths[i],
                r->security->transmitFrame,sizeof(r->security->transmitFrame));
            r->txHardware[i]=hardware;if(hardware){--r->ccmpEncryptCalls;++r->hardwareKeys.frames;}
            const auto end=workClockUs();if(end>=begin)r->ccmpEncryptTotalUs+=end-begin;
            if(!n||n>2046)return failTX("tx-ccmp-frame-invalid",slot);
            memcpy(r->txFrames[i],r->security->transmitFrame,n);r->txLengths[i]=uint16_t(n);}
        r->txPlaintext[i]=false;
    }
    Ath9k::AMPDU::Layout layout;LRC::Plan htPlan;unsigned overheadUs=0;
    const auto tid=r->queuedTID(r->txHead);const auto &agreement=r->blockAck.transmit(tid);
    const bool htData=r->station.htActive&&!r->txManagement[r->txHead]&&!r->txEAPOL[r->txHead];
    if(htData){
        htPlan=r->htRateControl.select(uint16_t(r->txLengths[r->txHead]+(r->txHardware[r->txHead]?8:0)),now);
        if(!htPlan.used)return failTX("tx-ht-rate-plan-empty");
        htPlan.stbc=_boardCalibration.txMask==3&&r->station.htPeer.rxSTBC;
        if(!append&&agreement.active&&frames>1){
            const unsigned maximum=agreement.window/2;if(maximum&&frames>maximum)frames=maximum;
            const auto first=W::le16(r->txFrames[r->txHead]+22)>>4;
            uint16_t lengths[R::txHardwareSlots]={};unsigned eligible=0;
            // TID 0 also labels non-QoS frames in the scheduler. Validate
            // the actual header and ACK policy of every aggregate member.
            for(;eligible<frames;++eligible){
                const auto index=(r->txHead+eligible)%R::txCapacity;
                if(r->txHardware[index]!=r->txHardware[r->txHead]||!r->canAggregateTX(index)||
                   ((W::le16(r->txFrames[index]+22)>>4)-first+4096U)%4096U>=agreement.window)break;
                lengths[eligible]=uint16_t(r->txLengths[index]+(r->txHardware[index]?8:0));
            }
            namespace P=Ath9k::LegacyTXPolicy;
            // Reserve a Block ACK at the mandatory 6 Mbps OFDM rate plus
            // the longest applicable protection exchange for this batch.
            overheadUs=P::duration(0x0b,32);
            bool rts=false;
            for(unsigned j=0;j<eligible;++j)if(lengths[j]+4U>r->txRTSThreshold)rts=true;
            if(r->station.htPeer.smps==1)for(unsigned j=0;j<htPlan.used;++j)
                if(htPlan.series[j].rate>=0x88)rts=true;
            if(rts||r->station.erpProtection||r->station.htPeer.protection)
                overheadUs+=P::duration(r->station.txRate,14,r->station.shortPreamble());
            if(rts)overheadUs+=P::duration(r->station.txRate,20,r->station.shortPreamble());
            layout=Ath9k::AMPDU::prepareTX(lengths,eligible,htPlan,r->station.htPeer.maximumAggregate,
                r->station.htPeer.density,r->htRateControl.shortGI,agreement.window,r->htRateControl.wide,
                unsigned(r->programmedAC[r->activeTXQueue].txop)*32U,overheadUs,r->txHardware[r->txHead],
                r->programmedAC[r->activeTXQueue].cwMin,r->programmedAC[r->activeTXQueue].cwMax);
            frames=layout.frames?layout.frames:1;
        }
    }
    const bool aggregate=layout.frames>=2;
    if(aggregate){
        const auto &edca=r->programmedAC[r->activeTXQueue];
        r->htRateControl.boundRetries(htPlan,layout.bytes,edca.cwMin,edca.cwMax,overheadUs);
    }
    for(unsigned slot=0;slot<frames;++slot){
        const auto dmaSlot=firstSlot+slot;
        const unsigned i=(r->txHead+slot)%R::txCapacity;auto &meta=r->txSlots[dmaSlot];meta=R::TXSlot();
        meta.disconnect=disconnecting;
        meta.apProbe=apProbe&&slot==0;
        T::Parameters p;p.bufferDMA=r->txBufferDMAs[dmaSlot];p.length=r->txLengths[i];p.hardwareCCMP=r->txHardware[i];p.power=r->txPower;
        p.chains=_boardCalibration.txMask==1?1:3;
        p.rate=(r->txManagement[i]||r->txEAPOL[i])?r->station.txRate:r->station.dataRate;
        p.noACK=(r->txFrames[i][4]&1U)!=0;
        p.nextDescriptorDMA=slot+1<frames?r->txDescriptorDMAs[dmaSlot+1]:0;
        p.interrupt=slot+1==frames;
        const bool ht=htData&&!r->txManagement[i]&&!r->txEAPOL[i];
        if(ht){
            meta.rates=slot&&!aggregate?r->htRateControl.select(p.length,now):htPlan;meta.rates.length=p.length;
            p.rate=meta.rates.series[0].rate;p.tries=meta.rates.series[0].tries;
            for(unsigned j=1;j<meta.rates.used;++j){p.fallbackRates[j-1]=meta.rates.series[j].rate;p.fallbackTries[j-1]=meta.rates.series[j].tries;}
            p.sgiSeries=meta.rates.sgiSeries;p.wideSeries=meta.rates.wideSeries;
        }else if(r->useLegacyRateControl&&!r->txManagement[i]&&!r->txEAPOL[i]&&r->rateControl.supported){
            meta.rates=r->rateControl.select(p.length,now);if(!meta.rates.used)return failTX("tx-legacy-rate-plan-empty",slot);
            p.rate=meta.rates.series[0].rate;p.tries=meta.rates.series[0].tries;
            for(unsigned j=1;j<meta.rates.used;++j){
                p.fallbackRates[j-1]=meta.rates.series[j].rate;p.fallbackTries[j-1]=meta.rates.series[j].tries;
            }
            r->station.dataRate=LRC::codes[r->rateControl.best];
        }
        meta.primaryRate=p.rate;meta.management=r->txManagement[i];meta.eapol=r->txEAPOL[i];meta.keepalive=r->txKeepalive[i];meta.powerNull=r->txPowerNull[i];meta.externalM4=r->txExternalM4[i];
        if(transaction){
            meta.saeTransaction=transaction;
            meta.saeAssociation=advanced->association;
            meta.saeCookie=advanced->authCookie;
        }
        namespace P=Ath9k::LegacyTXPolicy;
        const bool shortPreamble=r->station.shortPreamble();
        p.headerPadding=(r->txFrames[i][0]&0x8cU)==0x88U?2:0;
        meta.length=p.length;meta.hardwareCCMP=p.hardwareCCMP;meta.sequence=W::le16(r->txFrames[i]+22)>>4;meta.softwareRetries=r->txSoftwareRetries[i];meta.tid=r->queuedTID(i);
        p.aggregate=aggregate;p.aggregateFirst=aggregate&&slot==0;p.aggregateLast=aggregate&&slot+1==frames;
        p.aggregateLength=aggregate?layout.bytes:0;p.delimiters=aggregate&&slot+1<frames?layout.delimiters[slot]:0;
        p.durationUpdate=true;
        p.rtsProtect=!p.noACK&&p.length+4U>r->txRTSThreshold;
        if(!p.noACK&&ht&&r->station.htPeer.smps==1)for(unsigned series=0;series<meta.rates.used;++series)
            if((meta.rates.series[series].rate&0xf8U)==0x88U)p.rtsProtect=true;
        p.protectionRate=r->station.txRate;
        for(unsigned j=0;j<4;++j){
            const uint8_t base=j?p.fallbackRates[j-1]:p.rate;
            if(j&&!p.fallbackTries[j-1])continue;
            const bool erp=!p.noACK&&((r->station.erpProtection&&!P::cck(base))||(ht&&r->station.htPeer.protection));
            p.protectedSeries[j]=p.rtsProtect||erp;
            p.ctsProtect=p.ctsProtect||erp;
            const bool stbc=ht&&!p.noACK&&p.chains==3&&r->station.htPeer.rxSTBC&&base>=0x80&&base<=0x87;
            if(stbc)p.stbcSeries|=uint8_t(1U<<j);
            p.durations[j]=ht?Ath9k::HT20::duration(base,aggregate?layout.bytes:uint16_t(p.length+4+(p.hardwareCCMP?8:0)),
                meta.rates.sgi(j),meta.rates.wide(j),stbc):P::duration(base,uint16_t(p.length+4),shortPreamble);
            if(!p.durations[j])return failTX("tx-rate-duration-invalid",slot);
            if(j)p.fallbackRates[j-1]=P::hardwareRate(base,shortPreamble);
        }
        if(p.rtsProtect)p.ctsProtect=false;
        if(!p.rtsProtect&&!p.ctsProtect)p.protectionRate=0;
        else p.protectionRate=P::hardwareRate(p.protectionRate,shortPreamble);
        const bool bar=(r->txFrames[i][0]&0xfcU)==0x84U;
        const uint16_t response=bar?P::duration(P::responseRate(r->station.rates,r->station.rateCount,p.rate),32,shortPreamble):
            ht?Ath9k::HT20::ackDuration(r->station.rates,r->station.rateCount,p.rate):P::ackDuration(r->station.rates,r->station.rateCount,p.rate,shortPreamble);
        W::put16(r->txFrames[i]+2,p.noACK?0:response);
        p.rate=P::hardwareRate(p.rate,shortPreamble);
        meta.authorizes=r->txAuthorizes[i];
        const char *invalid=nullptr;
        if(!T::build(meta.image,p,&invalid)){
            setProperty("Ath9kStationTXBuildFailure",invalid);
            setProperty("Ath9kStationTXBuildFrameLength",static_cast<UInt64>(p.length),16);
            setProperty("Ath9kStationTXBuildAggregateLength",static_cast<UInt64>(p.aggregateLength),16);
            setProperty("Ath9kStationTXBuildHeaderPadding",static_cast<UInt64>(p.headerPadding),8);
            setProperty("Ath9kStationTXBuildNoACK",p.noACK);
            return failTX("tx-descriptor-build-failed",slot);
        }
        if(meta.authorizes&&(!meta.eapol||meta.management||frames!=1))return failTX("tx-authorization-frame-invalid",slot);
        const uint64_t offset=dmaSlot*R::txSlotStride;
        if(meta.saeTransaction){
            if(frames!=1||p.headerPadding||p.length>sizeof(r->saeTXFrame)||!r->txBytes||!r->txCommandPrepared){
                publishStationTXFailure("tx-sae-dma-staging-invalid",slot);return false;
            }
            // TX is idle and RX has a different DMA mapping. Populate the
            // wired buffer and publish both frame and descriptor together,
            // including any IODMACommand bounce buffer, before enabling TX.
            memcpy(r->saeTXFrame,r->txFrames[i],p.length);
            memcpy(r->txBytes+offset+2048,r->saeTXFrame,p.length);
            memcpy(r->txBytes+offset,&meta.image,sizeof(meta.image));
            const auto sync=r->txCommand->synchronize(kIODirectionOut);
            if(sync!=kIOReturnSuccess){
                setProperty("Ath9kExternalLastSAEDMASyncError",static_cast<UInt64>(uint32_t(sync)),32);
                publishStationTXFailure("tx-sae-dma-sync-failed",slot);
                // No descriptor was handed to the QCU. Stop the session
                // through the controlled idle path with verified DMA recovery.
                controlFailure("tx-sae-dma-sync-failed",PassiveStopMode::ControlIdle);
                return false;
            }
            continue;
        }
        bool published=false;
        if(p.headerPadding){const uint16_t padding=0;
            published=r->txCommand->writeBytes(offset+2048,r->txFrames[i],26)==26&&
                r->txCommand->writeBytes(offset+2048+26,&padding,2)==2&&
                r->txCommand->writeBytes(offset+2048+28,r->txFrames[i]+26,p.length-26)==UInt64(p.length-26);
        }else published=r->txCommand->writeBytes(offset+2048,r->txFrames[i],p.length)==p.length;
        if(!published||r->txCommand->writeBytes(offset,&meta.image,sizeof(meta.image))!=sizeof(meta.image)){
            publishStationTXFailure("tx-batch-publish-short");return false;
        }
    }
    if(append){
        // A completed or prefetched tail leaves the appended slots wholly
        // unpublished. Keep them queued for the next idle submission.
        OSSynchronizeIO();
        if(!liveTail())return armStationTXTimer();
        const auto next=r->txDescriptorDMAs[firstSlot];
        const uint64_t offset=(firstSlot-1)*R::txSlotStride+offsetof(T::Descriptor,link);
        if(r->txCommand->writeBytes(offset,&next,sizeof(next))!=sizeof(next))
            return failTX("tx-live-tail-link-write-short",firstSlot-1);
        OSSynchronizeIO();
        r->txBatchCount+=frames;
        r->txHead=(r->txHead+frames)%R::txCapacity;r->txCount-=frames;r->txSubmitted+=frames;
        r->txBatchFrames+=frames;r->txACSubmitted[r->activeTXQueue]+=frames;
        if(r->txBatchCount>r->txBatchHighWater)r->txBatchHighWater=r->txBatchCount;
        ++r->txLiveExtensions;r->txLiveExtendedFrames+=frames;
        // The QCU follows the updated link. Reassert TXE as ath9k does,
        // without changing TXDP or reclaiming any slot in the active chain.
        if(!T::write(tx,0x0840,1U<<r->activeTXQueue))return failTX("tx-live-kick-failed");
        return armStationTXTimer();
    }
    // Payload and the complete null-terminated chain are published before
    // transferring ownership. No whole-map sync-out touches an active batch.
    const bool scanProbe=r->scanTX&&frames==1&&r->txFrames[r->txHead][0]==0x40;
    OSSynchronizeIO();r->txInFlight=true;r->txAggregate=aggregate;
    if(aggregate){++r->htTXAggregates;r->htTXSubframes+=frames;}
    r->txStopVerified=false;r->txStartedMs=r->txBatchLaunchedMs=now;r->txBatchLaunchedUs=workClockUs();
    r->txBatchCount=frames;r->txBatchDone=0;r->lastPrimaryRate=r->txSlots[0].primaryRate;
    r->inFlightRates=r->txSlots[0].rates;r->inFlightEAPOL=r->txSlots[0].eapol;
    r->inFlightManagement=r->txSlots[0].management;r->inFlightAuthorizes=r->txSlots[0].authorizes;
    r->txHead=(r->txHead+frames)%R::txCapacity;r->txCount-=frames;r->txSubmitted+=frames;
    ++r->txBatches;r->txBatchFrames+=frames;if(frames>r->txBatchHighWater)r->txBatchHighWater=frames;
    r->txACSubmitted[r->activeTXQueue]+=frames;
    // BA inactivity follows actual TX activity, independently of whether
    // the peer's ACK arrives. Loss alone must not expire a busy agreement.
    if(htData&&agreement.active)r->blockAck.transmit(tid).lastActivity=now;
    if(!T::submit(tx,r->txDescriptorDMAs[0],r->activeTXQueue,r->txQueues))return failTX("tx-queue-submit-failed",0);
    if(scanProbe){
        if(_control&&_control->coverage.running)
            _control->coverage.probed|=Ath9kScanCoverage::bit(_control->channel);
        auto *visit=_advanced?_advanced->background:nullptr;
        if(visit&&visit->phase==Ath9kBackgroundState::Away)visit->probe.submitted=true;
        else if(_control&&_control->scan)_control->activeScan.submitted=true;
    }
    if(apProbe)r->station.probeSubmitted(now);
    if(transaction)++advanced->saeTX[transaction-1].submitted;
    return armStationTXTimer();
}
