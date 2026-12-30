#include "Ath9kRuntime.hpp"
#include "../Hardware/Families/AR9002/AR9287Regulatory.hpp"

namespace {
constexpr unsigned kInitialIQAttempts=2;
constexpr uint64_t kRadioStartMaxMs=20000;
constexpr uint64_t kInitialRadioMaxMs=kInitialIQAttempts*uint64_t(C::kAsyncIQMaxMs)+
    R::iqRetryIntervalMs+10000;
constexpr uint64_t kInitialAssociationMaxMs=45000;
constexpr uint64_t kScanDwellMs=350;
// Native full discovery needs time for a first RX frame and the IQ
// measurement it triggers. Do not charge either against response dwell.
constexpr uint64_t kMenuListenMs=650;
constexpr uint64_t kMenuProbeLimitMs=2200;
constexpr uint64_t kDirectedProbeReadyMs=4000;
constexpr uint64_t kScanHoldMs=1500;
constexpr unsigned kScanPowerTwiceDb=40;
static_assert(1000ULL*ATH9K_ADV_AUTH_PREPARATION_SECONDS>kRadioStartMaxMs+kInitialRadioMaxMs,
    "supplicant must wait through radio and IQ preparation");

void copyText(char *out,size_t n,const char *in){if(n)snprintf(out,n,"%s",in?in:"");}
const char *phaseName(uint32_t phase){
    switch(phase){case Ath9kIdle:return "idle";case Ath9kPreparing:return "preparing-radio";
    case Ath9kScanning:return "scanning";case Ath9kConnecting:return "connecting";
    case Ath9kConnected:return "connected";case Ath9kSleeping:return "sleeping";
    default:return "error";}
}
const char *initialConnectionError(Ath9kConnectionStage stage){
    using Stage=Ath9kConnectionStage;
    switch(stage){
    case Stage::Beacon:return "beacon-wait-timed-out";
    case Stage::Authentication:return "open-authentication-timed-out";
    case Stage::Association:return "association-timed-out";
    case Stage::WPA2Message1:return "wpa2-message-1-timed-out";
    case Stage::WPA2Message3:return "wpa2-message-3-timed-out";
    case Stage::WPA2Message4:return "wpa2-message-4-ack-timed-out";
    default:return "station-not-ready-timed-out";
    }
}
const char *initialRadioFailure(const R &rx,bool stopped,bool retriesExhausted,bool iqValid){
    if(stopped)return rx.status?rx.status:"rx-stopped-during-calibration";
    if(retriesExhausted)return "iq-retry-exhausted";
    if(rx.nfWaiting||rx.iqWaitingForNF||rx.periodicNF.pending)return "noise-floor-not-ready";
    if(rx.validFrames==rx.calibrationRXBase)return "no-valid-rx-frame";
    return iqValid?"station-tx-not-configured":"iq-not-valid";
}
}

bool Ath9kPCIDevice::initializeControl(){
    if(getProperty("Ath9kRuntimeControl")==kOSBooleanFalse||!_iqWorkLoop)return false;
    auto *c=new Ath9kControlState;if(!c)return false;
    c->timer=IOTimerEventSource::timerEventSource(this,controlTimerCallback);
    if(!c->timer||_iqWorkLoop->addEventSource(c->timer)!=kIOReturnSuccess){
        if(c->timer)c->timer->release();
        delete c;return false;}
    c->attached=true;_control=c;
    const auto *ssid=OSDynamicCast(OSString,getProperty("Ath9kStationSSID"));
    const auto *configuredCountry=OSDynamicCast(OSString,getProperty("Ath9kStationCountry"));
    if(configuredCountry&&Ath9k::Regulatory::country(configuredCountry->getCStringNoCopy()))
        memcpy(c->country,configuredCountry->getCStringNoCopy(),2);
    c->legacy=getProperty("Ath9kExperimentalAR9287Station")==kOSBooleanTrue&&ssid&&
        ssid->getCStringNoCopy()[0];
    // Only non-secret runtime enables. DMA is prepared once in start(),
    // outside the workloop gate, and remains dormant until explicit control.
    setProperty("Ath9kExperimentalAR9287PassiveRX",true);
    setProperty("Ath9kExperimentalAR9287ContinuousRX",true);
    setProperty("Ath9kExperimentalAR9287INI",true);
    setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);
    setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
    setProperty("Ath9kControlABI",static_cast<UInt64>(ATH9K_CONTROL_ABI),32);
    setProperty("Ath9kControlAccess","console-foreground-user-or-root");
    setProperty("Ath9kControlCredentialSource",c->legacy?"legacy-plist-opt-in":"userspace-pmk-volatile");
    setProperty("Ath9kPowerSaveMode","always-awake");
    return true;
}
bool Ath9kPCIDevice::armControlTimer(unsigned ms){
    if(!_control||!_control->timer||_serviceStopping||_passivePowerBlocked||!_devicePowerOn)return false;
    _control->timer->enable();
    if(_control->timer->setTimeoutMS(ms)==kIOReturnSuccess)return true;
    controlFailure("control-timer-failed");return false;
}
void Ath9kPCIDevice::controlTimerCallback(OSObject *owner,IOTimerEventSource *timer){
    auto *d=OSDynamicCast(Ath9kPCIDevice,owner);
    if(d&&d->_control&&d->_control->timer==timer&&!d->_serviceStopping)d->controlTick();
}
void Ath9kPCIDevice::finishControlScan(Ath9kScanResult result,const char *detail){
    auto *c=_control;
    ++c->scanSerial;
    c->scanProbeDeadline=c->scanProbeLimit=c->dwellDeadline=0;
    auto &s=c->coverage;
    if(s.running){
        s.running=false;
        // Keep the previous foreground snapshot when the user refreshes
        // while associated. Publish its serial last, once per scan.
        const auto metric=[&](const char *name,UInt64 value){
            char key[64];
            snprintf(key,sizeof(key),"Ath9k%sScan%s",s.background?"Background":"Foreground",name);
            setProperty(key,value,32);
        };
        unsigned fresh=0;
        // Count slots touched in this scan, even when timestamps tie.
        for(unsigned i=0;i<c->cache.count;++i)if(s.refreshedSlots[i/32]&(1U<<(i%32)))++fresh;
        const auto end=integratedNowMs(this);
        metric("DurationMs",end>=s.started?end-s.started:0);
        metric("VisitedMask",s.visited);metric("HeardMask",s.heard);
        metric("ProbeTXMask",s.probed);metric("ProbeTimeoutMask",s.expired);
        metric("RevisitMask",s.revisited);metric("Beacons",s.beacons);
        metric("ProbeResponses",s.responses);metric("Rejected",s.rejected);
        metric("MissingChannel",s.missingChannel);metric("AdjacentChannel",s.adjacent);
        metric("MalformedBeacons",s.malformed);metric("CacheCount",c->cache.count);
        metric("FreshBSSCount",fresh);metric("Result",result);metric("Serial",c->scanSerial);
    }
    setProperty("Ath9kControlLastScanResult",static_cast<UInt64>(result),32);
    setProperty("Ath9kControlLastScanDetail",detail);
    setProperty("Ath9kControlScanSerial",static_cast<UInt64>(c->scanSerial),32);
    auto *a=_advanced;
    if(a&&a->scanState==Ath9kAdvancedState::ScanRunning){
        a->scanResult=result;
        a->scanSerial=c->scanSerial;
        a->scanState=Ath9kAdvancedState::ScanFinished;
    }
}
void Ath9kPCIDevice::cancelControlScan(){
    auto *c=_control;
    if(_advanced&&_advanced->deferredScan.pending){
        _advanced->deferredScan={};
        finishControlScan(Ath9kScanCancelled,"wake-scan-cancelled");
        setProperty("Ath9kExternalDeferredScan","cancelled");
    }
    auto *visit=_advanced?_advanced->background:nullptr;
    if(visit&&visit->phase!=Ath9kBackgroundState::ChannelSwitch){
        visit->cancel=true;
        visit->remaining=0;
        if(visit->phase==Ath9kBackgroundState::Away)visit->deadline=integratedNowMs(this)+150;
    }
    if(c->scan){
        c->scanCancelled=true;
        c->remainingMask=0;
        if(!c->waiting)c->pending=true;
    }
}
void Ath9kPCIDevice::controlFailure(const char *reason,PassiveStopMode mode){
    auto *c=_control;if(!c)return;
    if(c->phase!=Ath9kRadioError||!c->error[0])copyText(c->error,sizeof(c->error),reason);
    if(c->scan)finishControlScan(Ath9kScanFailed,reason);
    c->phase=Ath9kRadioError;c->pending=c->scan=c->waiting=c->csaPending=false;
    c->initialRadioDeadline=c->scanHoldDeadline=0;
    if(c->timer){c->timer->cancelTimeout();c->timer->disable();}
    abortBackgroundScan(Ath9kScanFailed,reason);
    stopPassiveRX(reason,mode);
    if(_integratedAsyncPending||_integratedRunning||_resetReinitPending||_recoveryPending)
        (void)stopIntegratedIQAction(this,nullptr,nullptr,nullptr,nullptr);
    setProperty("Ath9kControlLastError",c->error);
}
void Ath9kPCIDevice::controlInitialConnectionFailure(const char *reason){
    auto *c=_control;if(!c)return;
    c->profileValid=false;
    AthSecurity::wipe(&c->profile,sizeof(c->profile));
    controlFailure(reason);
    if(_passiveRX&&_passiveRX->security)_passiveRX->security->forget();
}
void Ath9kPCIDevice::refreshControlChannels(unsigned requested){
    auto *c=_control;if(!c)return;
    Ath9k::AR9287Regulatory::coverage(_boardCalibration,c->country,requested,c->channels,c->channelPlan);
    c->rxMask=c->channels.rx;c->txMask=c->channels.tx;
    c->preparedPowerLimit=requested;c->channelsPrepared=true;
    setProperty("Ath9kControlCountryRXMask",static_cast<UInt64>(c->channels.countryRX),16);
    setProperty("Ath9kControlCountryTXMask",static_cast<UInt64>(c->channels.countryTX),16);
    setProperty("Ath9kControlPreparedRXMask",static_cast<UInt64>(c->rxMask),16);
    setProperty("Ath9kControlPreparedTXMask",static_cast<UInt64>(c->txMask),16);
    setProperty("Ath9kControlRejectedRXMask",static_cast<UInt64>(c->channels.rejectedRX),16);
    setProperty("Ath9kControlRejectedTXMask",static_cast<UInt64>(c->channels.rejectedTX),16);
    for(unsigned ch=1;ch<=13;++ch){char key[64];
        snprintf(key,sizeof(key),"Ath9kControlChannel%uPowerPlan",ch);
        setProperty(key,Ath9k::AR9287PowerControl::name(c->channels.power[ch-1],!_boardCalibration.openLoop));
        snprintf(key,sizeof(key),"Ath9kControlChannel%uTXPolicy",ch);
        setProperty(key,Ath9k::Regulatory::name(c->channels.transmit[ch-1]));
    }
    // Public board calibration bytes, not credentials. These preserve the
    // actual TX-two-chain CTL rows for diagnosing a strict-planner rejection.
    for(unsigned i=0;i<_boardCalibration.ctlCount&&i<Ath9k::AR9287Calibration::kCtlRecords;++i){
        char key[64],row[96];const auto &ctl=_boardCalibration.ctl[i];const auto *e=ctl.edges[1];
        snprintf(key,sizeof(key),"Ath9kControlCTL%uIndex",i);
        setProperty(key,static_cast<UInt64>(ctl.index),8);
        snprintf(key,sizeof(key),"Ath9kControlCTL%uTX2Edges",i);
        snprintf(row,sizeof(row),"%u:%02x,%u:%02x,%u:%02x,%u:%02x",e[0].channelBin,e[0].control,
            e[1].channelBin,e[1].control,e[2].channelBin,e[2].control,e[3].channelBin,e[3].control);
        setProperty(key,row);
    }
}
bool Ath9kPCIDevice::applyControlStation(bool reuseScan){
    auto *r=_passiveRX;auto *c=_control;
    if(!r||!c||!c->owned||!c->profileValid||(!reuseScan&&(r->active||r->lease))||!r->txMapped)return false;
    const auto &p=c->profile;W::Config cfg;
    memcpy(cfg.mac,_macAddress,6);memcpy(cfg.bssid,p.bssid,6);memcpy(cfg.ssid,p.ssid,p.ssidLength);
    cfg.ssidLength=uint8_t(p.ssidLength);cfg.channel=uint8_t(p.channel);cfg.enabled=true;
    cfg.externalMLME=_advanced&&_advanced->active;cfg.secure=p.security==Ath9kWPA2PSK;cfg.htEnabled=(p.flags&Ath9kHT20)!=0;
    cfg.externalSAE=cfg.externalMLME&&_advanced->security==Ath9kSecuritySAE;
    cfg.allowTKIPGroup=cfg.secure&&!cfg.externalMLME;
    const auto htProfile=Ath9kHTRadioProfile(_boardCalibration.rxMask,_boardCalibration.txMask,true,false,
        getProperty("Ath9kAR9287LargeRX")!=kOSBooleanFalse,false,true);
    cfg.setHTProfile(htProfile);
    cfg.secondary=p.flags&Ath9kHT40Plus?1:p.flags&Ath9kHT40Minus?-1:0;
    cfg.hardwareRXCCMP=cfg.secure&&(cfg.externalMLME?bool(_advanced->flags&Ath9kAdvRXCCMP):
        getProperty("Ath9kAR9287HardwareCCMPRX")==kOSBooleanTrue);
    cfg.hardwareCCMP=(p.flags&Ath9kHardwareCCMP)!=0;cfg.powerSave=(p.flags&Ath9kPowerSave)!=0;
    cfg.uapsd=cfg.powerSave&&getProperty("Ath9kUAPSD")==kOSBooleanTrue;cfg.amsduEnabled=(p.flags&Ath9kTXAMSDU)!=0;
    if(!r->station.configure(cfg))return false;
    if(r->security){delete r->security;r->security=nullptr;}
    if(cfg.secure){r->security=new Ath9kSecuritySession;if(!r->security)return false;
        memcpy(r->security->pmk,p.pmk,32);r->security->external=cfg.externalMLME;
        r->security->pmf.negotiated=cfg.externalMLME&&(_advanced->flags&Ath9kAdvPMF);}
    r->stationRequested=true;r->continuous=true;
    r->useLegacyRateControl=getProperty("Ath9kLegacyRateControl")!=kOSBooleanFalse;
    const auto *batch=OSDynamicCast(OSNumber,getProperty("Ath9kTXBatchLimit"));
    const auto *rts=OSDynamicCast(OSNumber,getProperty("Ath9kStationRTSThreshold"));
    r->txBatchLimit=batch!=nullptr?batch->unsigned32BitValue():R::txHardwareSlots;
    const auto threshold=rts!=nullptr?rts->unsigned32BitValue():2347U;
    if(!r->txBatchLimit||r->txBatchLimit>R::txHardwareSlots||threshold>2347)return false;
    r->txRTSThreshold=uint16_t(threshold);
    if(_networkEnabled)r->station.enable();else r->station.disable();
    return true;
}
bool Ath9kPCIDevice::scanRadioReusable(uint64_t now){
    const auto *r=_passiveRX;
    const auto &cal=_iqIntegratedReport;
    if(!r||!r->active||!r->streaming||!r->lease||r->engine.failure||!r->engine.running||
       r->retainedForSafety||!r->stationConfigured||r->stationLink||r->security||r->txBlocked||
       r->txOutstanding()||r->nfWaiting||r->periodicNF.pending||r->rfKillBlocked||r->adcDC.pending||
       cal.asyncIQ.ht40||cal.asyncIQ.pending||!cal.iqValid||!cal.asyncIQ.report.iqValid||
       now<cal.asyncIQ.report.iqLastCompleteMs||now-cal.asyncIQ.report.iqLastCompleteMs>R::iqValidityIntervalMs||
       _resetReinitPending||_recoveryPending||
       _systemSleeping||!_devicePowerOn||_passivePowerBlocked||_recoveryUncertain||!_networkEnabled)
        return false;
    const E::Bus bus{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    return T::idle(bus,r->txQueues);
}
bool Ath9kPCIDevice::controlRetune(uint8_t channel,bool station){
    auto *c=_control;auto *r=_passiveRX;
    if(!c||!r||!r->mapped||!r->txMapped||!_boardCalibrationValid||_recoveryUncertain||
       r->retainedForSafety||_passivePowerBlocked||!_devicePowerOn||_systemSleeping||
       channel<1||channel>13||!(c->rxMask&(1U<<(channel-1))))return false;
    if(station&&!(c->txMask&(1U<<(channel-1))))return false;
    const uint64_t now=integratedNowMs(this);
    const int extension=c->profile.flags&Ath9kHT40Plus?1:c->profile.flags&Ath9kHT40Minus?-1:0;
    unsigned limit=station?c->cache.cappedPower(c->profile.bssid,channel,c->country,now,c->profile.powerLimitTwiceDb,extension,&c->powerSources):
        (c->profileValid?c->profile.powerLimitTwiceDb:kScanPowerTwiceDb);
    if(station){
        if(!limit&&extension){
            limit=c->cache.cappedPower(c->profile.bssid,channel,c->country,now,c->profile.powerLimitTwiceDb);
            c->profile.flags&=~uint32_t(Ath9kHT40Plus|Ath9kHT40Minus);
        }
        if(limit&&limit<c->profile.powerLimitTwiceDb)c->profile.powerLimitTwiceDb=limit;
        setProperty("Ath9kStationBSSPowerLimitTwiceDb",limit,32);
        if(!limit)return false;
    }
    const bool keepScan=station&&c->scanHoldDeadline>now&&c->scanHoldGeneration==_resetGeneration&&
        c->channel==channel&&
        !(c->profile.flags&(Ath9kHT40Plus|Ath9kHT40Minus))&&memcmp(c->country,r->regulatory.country,2)==0&&
        r->regulatory.requestedLimit==kScanPowerTwiceDb&&_iqIntegratedReport.channelFrequencyMHz==2407U+5U*channel&&
        scanRadioReusable(now);
    c->scanHoldDeadline=0;
    if(keepScan){
        // Reuse this exact channel's IQ. ConfigureStationTX validates and
        // programs the requested power before enabling ACK or starting TX.
        setProperty("Ath9kStationPowerLimitTwiceDb",static_cast<UInt64>(limit),32);
        if(!applyControlStation(true)||!configureStationTX())return false;
        c->pending=false;c->waiting=true;c->readyDeadline=now+kRadioStartMaxMs;
        c->initialRadioDeadline=0;
        setProperty("Ath9kControlScanHandoffReuses",++c->scanHoldReuses,64);
        setProperty("Ath9kControlScanHandoff","reused-channel-iq");
        return true;
    }
    if(_integratedAsyncPending&&!r->active)return false;
    if(r->lease)stopPassiveRX("control-retune",PassiveStopMode::ControlRetune);
    if(r->retainedForSafety||_recoveryUncertain||r->active||r->lease)return false;
    // Do not reclaim an active DMA chain or cancel/replay an analog journal.
    if(_iqTimer){_iqTimer->cancelTimeout();_iqTimer->enable();}
    c->channel=channel;c->csaQuiet=false;
    setProperty("Ath9kAR9287DiagnosticChannel",static_cast<UInt64>(channel),32);
    setProperty("Ath9kStationCountry",c->country);
    setProperty("Ath9kStationPowerLimitTwiceDb",static_cast<UInt64>(limit),32);
    const auto *background=_advanced?_advanced->background:nullptr;
    r->scanTX=((c->scan&&c->activeScan.requested)||(background&&background->phase==Ath9kBackgroundState::Away&&background->activeRequested))&&
        (c->txMask&(1U<<(channel-1)));
    r->stationRequested=station||r->scanTX;r->stationConfigured=false;c->activeScan.channel();
    if(station){if(!applyControlStation())return false;}
    else{r->station.disable();if(r->security)r->security->reset();
        if(r->scanTX){W::Config cfg;memcpy(cfg.mac,_macAddress,6);memcpy(cfg.bssid,_macAddress,6);
            cfg.ssid[0]='*';cfg.ssidLength=1;cfg.channel=channel;cfg.htEnabled=false;
            if(!r->station.configure(cfg))return false;}}

    if(!r->engine.busMasterAttempted&&!_integratedAttempted){
        // The first app operation can occur after an idle sleep/wake. Prove
        // the unused DMA engines idle, then perform the same fresh reset as
        // every later channel change; stale pre-sleep PLL text is no proof.
        _pci->setMemoryEnable(true);if(!passiveBusMaster(this,false))return false;
        const uint32_t idle[][2]={{0x0008,Ath9k::AR9002LegacyRX::kRXEnable},
            {0x0840,0x3ffU},{0x0a00,3U},{0x0a04,3U},{0x0a08,3U},{0x0a0c,3U},{0x806c,0x01f00000U},
            {E::kIER,0xffffffffU},{E::kAsyncEnable,0xffffffffU},{E::kSyncEnable,0xffffffffU}};
        for(const auto &proof:idle){uint32_t value=0;
            if(!Ath9k::Ath9kKernelMMIO::read32(_powerMap,proof[0],&value)||
               Ath9k::AR9002RXPreflight::suspicious(value)||(value&proof[1]))return false;}
        uint32_t dma=0;
        if(!Ath9k::Ath9kKernelMMIO::read32(_powerMap,0x00fc,&dma)||
           Ath9k::AR9002RXPreflight::suspicious(dma)||(dma&0x7f0U)==0x1c0U)return false;
        r->engine.stopped=r->engine.busMasterOff=r->engine.interruptsOff=r->engine.pcuIdle=true;
        if(!_hardwareLifecycle.stop())return false;
        _operationalRecoverable=true;
    }
    // A known stop quirk already performed and proved the hardware reset.
    // Reuse that continuation with the new channel/profile, rather than reset
    // twice or reuse the previous channel's IQ. INI runs on the next timer stack.
    if(_resetReinitPending){
        if(!r->dmaResetProofVerified||!r->engine.stopped||!_operationalRecoverable||
           _iqTimer->setTimeoutMS(1)!=kIOReturnSuccess)return false;
    }else if(!resumeOperationalRX())return false;
    c->pending=false;c->waiting=true;c->phase=Ath9kPreparing;
    c->readyDeadline=integratedNowMs(this)+kRadioStartMaxMs;
    c->initialRadioDeadline=c->dwellDeadline=0;
    return true;
}
void Ath9kPCIDevice::beginVoluntaryDisconnect(uint16_t reason){
    auto *c=_control;
    auto *r=_passiveRX;
    if(!c||(c->cancel&&c->forget))return;
    if(c->phase==Ath9kIdle&&!c->profileValid&&!c->scan&&!c->pending&&!c->waiting&&
       (!r||(!r->active&&!r->lease)))return;
    auto *a=_advanced;
    cancelControlScan();
    const bool protectedManagement=r&&r->security&&r->security->pmf.negotiated;
    const bool validKey=!protectedManagement||r->security->ccmp.pairwise.installed;
    const bool canTransmit=r&&!c->cancel&&stationTXOperational()&&r->stationLink&&r->station.phase==W::Phase::Associated&&
        r->lease&&r->engine.running&&!r->engine.failure&&!r->txBlocked&&!r->retainedForSafety&&
        !c->csaQuiet&&(!a||!a->background)&&!r->adcDC.pending&&
        !_iqIntegratedReport.asyncIQ.pending&&_iqIntegratedReport.iqValid&&validKey&&wakeStationRadio();
    if(r)r->txCount=0;
    if(canTransmit){
        size_t length=r->station.header(r->managementScratch,sizeof(r->managementScratch),0xc0);
        if(length){
            W::put16(r->managementScratch+length,reason);
            c->disconnectTXPending=enqueueStationControl(r->managementScratch,length+2);
            c->disconnectDeadline=integratedNowMs(this)+250;
        }
    }
    setProperty("Ath9kDisconnectReason",reason,16);
    setProperty("Ath9kDisconnectTXProtected",c->disconnectTXPending&&protectedManagement);
    setProperty("Ath9kDisconnectTXStatus",c->disconnectTXPending?"queued":"local-only");
    c->owned=c->cancel=c->forget=true;
    c->restore=c->wakeReconnect=c->csaPending=c->profileValid=false;
    AthSecurity::wipe(&c->profile,sizeof(c->profile));
    if(a){
        if(a->background&&a->background->security)a->background->security->forget();
        a->active=a->roamHold=a->authorizeRequested=a->readyPending=false;
        a->assocComebackAt=0;
        a->clearM4();
    }
    // The queued wire image already carries the old PTK's MIC and PN.
    // Keep only ciphertext until completion, even if the client closes.
    if(r){
        if(r->security)r->security->forget();
        r->hardwareKeys.invalidate();
    }
}

void Ath9kPCIDevice::finishDisconnectTX(const char *status){
    if(!_control||!_control->disconnectTXPending)return;
    _control->disconnectTXPending=false;
    setProperty("Ath9kDisconnectTXStatus",status);
}

void Ath9kPCIDevice::controlTick(){
    auto *c=_control;auto *r=_passiveRX;
    if(!c||!c->owned||_serviceStopping||_systemSleeping||!_devicePowerOn||_passivePowerBlocked)return;
    const uint64_t now=integratedNowMs(this);
    if(now<c->lastNow){controlFailure("control-clock-regressed");return;}c->lastNow=now;
    if(_recoveryUncertain||!r||r->retainedForSafety){controlFailure("radio-requires-power-cycle");return;}
    // A cancel/disconnect waits for the short initial AGC/NF transaction,
    // then uses the normal joint stop. It never tears down owned mappings.
    if(_advanced&&_advanced->fatal){advancedTick(now);return;}
    if(c->disconnectTXPending){
        if(now>=c->disconnectDeadline)finishDisconnectTX("deadline");
        else if(!stationTXOperational()||r->txBlocked)finishDisconnectTX("radio-unavailable");
        else if(!serviceStationTX(now)){controlFailure("disconnect-tx-failed");return;}
        if(c->disconnectTXPending){(void)armControlTimer(5);return;}
    }
    if(c->cancel)abortBackgroundScan(Ath9kScanCancelled,"user-disconnect");
    if(!c->cancel&&serviceBackgroundScan(now)){
        if(c->phase!=Ath9kRadioError)(void)armControlTimer(10);
        return;
    }
    if(c->cancel&&(!_integratedAsyncPending||r->active)&&!_resetReinitPending){
        c->scanHoldDeadline=0;
        stopPassiveRX("user-disconnect",PassiveStopMode::ControlIdle);
        if(_recoveryUncertain||r->retainedForSafety||r->active||r->lease){
            controlFailure("disconnect-stop-unverified");return;}
        if(c->scan)finishControlScan(Ath9kScanCancelled,"user-cancelled");
        c->scan=c->pending=c->waiting=c->restore=c->roaming=c->cancel=c->csaPending=false;
        c->initialRadioDeadline=0;
        c->phase=Ath9kIdle;r->stationRequested=false;r->station.disable();
        if(r->security){delete r->security;r->security=nullptr;}
        if(c->forget){AthSecurity::wipe(&c->profile,sizeof(c->profile));c->profileValid=false;c->forget=false;}
        return;
    }
    if(c->scanHoldDeadline&&!c->pending){
        if(now<c->scanHoldDeadline&&r->active){
            (void)armControlTimer(static_cast<unsigned>(c->scanHoldDeadline-now));
            return;
        }
        c->scanHoldDeadline=0;
        stopPassiveRX("scan-handoff-expired",PassiveStopMode::ControlIdle);
        if(_recoveryUncertain||r->retainedForSafety)controlFailure("scan-handoff-stop-unverified");
        return;
    }
    if(r->stationLink&&!(_advanced&&_advanced->background)&&r->station.config.secondary){
        if(c->coexist.reportPending&&!r->txBlocked&&r->txCount<R::txCapacity){
            uint8_t payload[22]={};const auto count=c->coexist.report(payload,sizeof(payload),now);
            if(count){const auto header=r->station.header(r->managementScratch,sizeof(r->managementScratch),0xd0);
                memcpy(r->managementScratch+header,payload,count);
                if(!enqueueStationControl(r->managementScratch,header+count)){controlFailure("coexistence-report-queue-failed");return;}}
        }
        if(c->coexist.restricted(now)&&!c->coexist.reportPending&&!r->txOutstanding()){
            if(r->station.config.externalMLME){
                if(startExternalChannelSwitch(c->channel)||c->phase==Ath9kRadioError)return;
            }
            c->profile.flags&=~uint32_t(Ath9kHT40Plus|Ath9kHT40Minus);r->txBlocked=true;
            if(r->station.config.externalMLME){r->station.lost(now,4);
                invalidateExternalAssociation(4,nullptr,0,"ht40-coexistence");stationLinkUpdate();}
            else{c->pending=true;c->phase=Ath9kPreparing;}
        }
        // Periodic OBSS work uses the existing ACK-gated background scan.
        if(!c->coexist.nextScan)c->coexist.nextScan=now+uint64_t(c->coexist.scanIntervalSeconds)*1000;
        if(now>=c->coexist.nextScan&&_advanced&&!_advanced->background){
            if(startBackgroundScan())c->coexist.nextScan=now+uint64_t(c->coexist.scanIntervalSeconds)*1000;}
    }
    if(c->scan&&now>=c->scanDeadline){
        finishControlScan(Ath9kScanTimedOut,"scan-overall-deadline-exceeded");
        c->scan=false;
        controlFailure("scan-overall-deadline-exceeded");return;
    }
    if(c->scan&&!c->waiting&&!c->pending&&!r->active){
        controlFailure("scan-rx-stopped");return;
    }
    if(c->scan&&c->scanCancelled&&c->waiting&&!_resetReinitPending&&(!_integratedAsyncPending||r->active)){
        c->waiting=false;
        c->pending=true;
    }
    if(c->csaPending&&now>=c->csaAt&&!c->scan&&!c->waiting){
        if(!c->csaChannel||!c->csaLimit){controlFailure("csa-channel-not-permitted");return;}
        if(c->csaLimit<c->profile.powerLimitTwiceDb)c->profile.powerLimitTwiceDb=c->csaLimit;
        c->csaLimit=255;
        if(r->station.config.externalMLME){
            c->csaPending=false;
            if(!startExternalChannelSwitch(c->csaChannel)&&c->phase!=Ath9kRadioError)
                controlFailure("channel-switch-could-not-preserve-session");
            return;
        }
        if(c->channel!=c->csaChannel)++c->csaCount;
        c->profile.channel=c->csaChannel;c->pending=true;c->csaPending=false;
    }
    if(c->waiting){
        const bool external=r->station.config.externalMLME;
        const bool preparingStation=!c->scan&&c->profileValid&&(external||!c->connectedOnce);
        const bool stationReady=r->stationConfigured&&_iqIntegratedReport.iqValid;
        if(r->active&&(!preparingStation||stationReady)){
            c->waiting=false;
            c->initialRadioDeadline=0;
            c->phase=c->scan?Ath9kScanning:Ath9kConnecting;
            if(c->scan){
                c->coverage.visited|=Ath9kScanCoverage::bit(c->channel);
                const bool targeted=c->activeScan.length||c->singleChannelScan;
                const bool menu=c->coverage.menuSweep&&!targeted;
                const auto listen=menu?kMenuListenMs:kScanDwellMs;
                if(r->scanTX){
                    c->scanProbeDeadline=now+(targeted?kDirectedProbeReadyMs:listen);
                    c->scanProbeLimit=menu?now+kMenuProbeLimitMs:c->scanProbeDeadline;
                }else c->dwellDeadline=now+listen;
            }
            else c->readyDeadline=now+((_advanced&&_advanced->active)?180000:kInitialAssociationMaxMs);
        }else if(preparingStation&&(r->active||c->initialRadioDeadline)){
            // RX must run before IQ starts. Budget the initial measurement,
            // the verified retry interval and one full retry separately.
            if(!c->initialRadioDeadline)c->initialRadioDeadline=now+kInitialRadioMaxMs;
            const bool stopped=!r->active&&!_integratedAsyncPending&&!_resetReinitPending&&!_recoveryPending;
            const auto &iq=_iqIntegratedReport.asyncIQ.report;
            const bool retriesExhausted=iq.iqTimeouts>=kInitialIQAttempts;
            if(stopped||retriesExhausted||now>=c->initialRadioDeadline){
                const char *detail=initialRadioFailure(*r,stopped,retriesExhausted,iq.iqValid);
                setProperty("Ath9kControlInitialRadioFailure",detail);
                if(external)setProperty("Ath9kExternalLastAuthPreparationFailure",detail);
                controlInitialConnectionFailure(_networkEnabled?"station-not-ready-timed-out":"network-interface-disabled");
                return;
            }
        }else if((!_integratedAsyncPending&&!_resetReinitPending)||now>=c->readyDeadline){
            controlFailure("radio-preparation-failed-or-timed-out");return;
        }
    }
    if(c->scan&&!c->waiting&&!c->pending&&r->scanTX&&r->active){
        auto &probe=c->activeScan;
        if(probe.submitted&&!c->dwellDeadline)c->dwellDeadline=now+kScanDwellMs;
        // Extend only a progressing visit, once, relative to RX start.
        // A silent channel cannot keep extending the scan on timer ticks.
        if(!probe.submitted&&now>=c->scanProbeDeadline&&now<c->scanProbeLimit&&
           _networkEnabled&&!r->rfKillBlocked&&!r->txBlocked&&
           (r->validFrames>r->calibrationRXBase||_iqIntegratedReport.asyncIQ.pending||
            r->stationConfigured||probe.attempts))
            c->scanProbeDeadline=c->scanProbeLimit;
        if(!probe.submitted&&now>=c->scanProbeDeadline){
            c->coverage.expired|=Ath9kScanCoverage::bit(c->channel);
            c->scanPassiveFallback=true;
            c->dwellDeadline=now;
        }else if(!c->dwellDeadline||now<c->dwellDeadline){
            const bool ready=r->stationConfigured&&_iqIntegratedReport.iqValid&&
                !_iqIntegratedReport.asyncIQ.pending&&!r->nfWaiting&&!r->periodicNF.pending&&
                _networkEnabled&&!r->rfKillBlocked&&!r->txBlocked&&r->txOutstanding()<R::txCapacity;
            const auto length=probe.probe(r->managementScratch,sizeof(r->managementScratch),
                _macAddress,c->channel,now,ready);
            if(length&&!enqueueStationControl(r->managementScratch,length)){controlFailure("active-scan-queue-failed");return;}
        }
    }
    if(c->scan&&!c->waiting&&!c->pending&&c->dwellDeadline&&now>=c->dwellDeadline){
        c->pending=true;c->dwellDeadline=0;
    }
    if(c->pending&&!c->waiting){
        if(c->scan){
            if(!c->remainingMask){
                const bool handoff=c->singleChannelScan&&_advanced&&
                    _advanced->scanState==Ath9kAdvancedState::ScanRunning&&!c->scanCancelled&&
                    !c->restore&&c->cache.count&&r->scanTX&&c->activeScan.submitted&&scanRadioReusable(now);
                if(handoff){
                    if(!setStationACKPolicy(false)){controlFailure("scan-handoff-ack-disable-failed");return;}
                    c->scanHoldGeneration=_resetGeneration;
                    c->scanHoldDeadline=now+kScanHoldMs;
                    setProperty("Ath9kControlScanHandoff","awaiting-authentication");
                }else{
                    stopPassiveRX("scan-complete",c->restore&&c->profileValid?
                        PassiveStopMode::ControlRetune:PassiveStopMode::ControlIdle);
                    if(_recoveryUncertain||r->retainedForSafety||r->active||r->lease){
                        controlFailure("scan-stop-unverified");return;}
                }
                const auto result=c->scanCancelled?Ath9kScanCancelled:
                    c->scanPassiveFallback?Ath9kScanPassiveFallback:Ath9kScanComplete;
                finishControlScan(result,c->scanCancelled?"user-cancelled":
                    c->scanPassiveFallback?"probe-readiness-deadline":"complete");
                c->scan=false;r->scanTX=false;
                if(c->restore&&c->profileValid){
                    if(c->roaming){const auto *best=c->cache.best(c->profile,c->txMask,now,true,c->country);
                        if(best){if(!Ath9k::RadioDiscovery::same(best->bssid,c->profile.bssid,6)||best->channel!=c->profile.channel)++c->roamCount;
                            memcpy(c->profile.bssid,best->bssid,6);c->profile.channel=best->channel;}}
                    c->restore=c->roaming=false;
                }else{
                    c->pending=false;c->phase=Ath9kIdle;
                    if(handoff)(void)armControlTimer(kScanHoldMs);
                    return;
                }
            }
            if(c->scan){unsigned ch=1;while(ch<=13&&!(c->remainingMask&(1U<<(ch-1))))++ch;
                if(ch>13){controlFailure("invalid-scan-channel-plan");return;}
                c->remainingMask&=uint16_t(~(1U<<(ch-1)));
                if(!controlRetune(uint8_t(ch),false)){controlFailure("scan-retune-failed");return;}
            }
        }
        if(!c->scan&&c->pending){
            if(!c->profileValid||!controlRetune(uint8_t(c->profile.channel),true)){
                controlFailure("connection-retune-failed");return;}
        }
    }
    if(!c->scan&&!c->pending&&!c->waiting&&c->profileValid&&r->stationRequested){
        if(r->stationLink&&!(_advanced&&_advanced->roamHold)){
            c->phase=Ath9kConnected;c->connectedOnce=true;c->linkLostSince=0;c->roamAttempts=0;
        }
        else{
            if(c->phase==Ath9kConnected){c->phase=Ath9kConnecting;c->readyDeadline=now+20000;}
            if(!c->linkLostSince)c->linkLostSince=now;
            r->station.honorComeback(c->readyDeadline);
            if(now>=c->readyDeadline){
                if(!r->station.config.externalMLME&&!c->connectedOnce){
                    controlInitialConnectionFailure(_networkEnabled?initialConnectionError(c->connectionStage):"network-interface-disabled");
                    return;
                }
                if(!(c->profile.flags&Ath9kAutoReconnect)||c->roamAttempts>=3){
                    controlFailure("association-or-key-handshake-timed-out");return;}
                if(!c->lastRoam||now-c->lastRoam>=60000){
                    ++c->roamAttempts;c->lastRoam=now;c->scan=c->restore=c->roaming=c->pending=true;
                    c->activeScan=Ath9k::ActiveScan::State();
                    c->scanCancelled=c->scanPassiveFallback=false;
                    c->singleChannelScan=false;
                    c->coverage.begin(now,false,false);
                    c->remainingMask=c->rxMask;c->scanDeadline=now+90000;c->cache.clear();c->csaPending=false;
                }
            }
        }
    }
    advancedTick(now);
    (void)armControlTimer();
}
bool Ath9kPCIDevice::controlSwitchAction(const uint8_t *p,size_t n,bool verified){
    auto *c=_control;auto *r=_passiveRX;
    if(!c||!r||!c->owned||c->scan||c->waiting||c->pending||c->cancel||c->csaPending||
       !c->profileValid||!r->stationLink||!r->active||(_advanced&&_advanced->background)||
       n<26||!W::equal(p+10,c->profile.bssid,6)||!W::equal(p+16,c->profile.bssid,6)||
       (!W::equal(p+4,_macAddress,6)&&!(p[4]==255&&p[5]==255&&p[6]==255&&p[7]==255&&p[8]==255&&p[9]==255))||
       (!verified&&((p[1]&0x40U)||p[24]==9)))return false;
    Ath9k::RadioDiscovery::SwitchAction action;
    if(!action.parse(p,n))return false;
    const unsigned dest=action.publicOnly?c->channel:action.target;
    if(dest==c->channel&&!action.quiet)return true;
    const auto wait=Ath9k::RadioDiscovery::switchDelayMs(action.publicOnly?2:action.count,r->station.beaconIntervalTU);
    c->csaChannel=dest>=1&&dest<=13&&(c->txMask&(1U<<(dest-1)))?uint8_t(dest):0;
    c->csaPending=true;c->csaLimit=255;c->csaAt=integratedNowMs(this)+wait;
    if(action.quiet){
        c->csaQuiet=true;r->txBlocked=true;
        if(!stopStationTX()||!setStationACKPolicy(false)){controlFailure("csa-quiet-stop-failed");return true;}
    }
    (void)armControlTimer(1);return true;
}
void Ath9kPCIDevice::controlObserve(const uint8_t *p,size_t n,int rssi,uint64_t now){
    auto *c=_control;auto *r=_passiveRX;
    if(!c||!c->owned||!r||!r->active)return;
    Ath9k::RadioDiscovery::Announcement announcement;
    if(!Ath9k::RadioDiscovery::parse(p,n,c->channel,
        Ath9k::RadioDiscovery::signalDbm(rssi),now,announcement,true)){
        if(c->coverage.running){
            ++c->coverage.rejected;
            if(announcement.missingChannel)++c->coverage.missingChannel;
            if(announcement.adjacent)++c->coverage.adjacent;
        }
        return;
    }
    announcement.constrainLocalPower(c->country);
    if(c->coverage.running)c->coverage.received(c->channel,(p[0]&0xfcU)==0x50U);
    if(!announcement.missingChannel)advancedEvent(Ath9kEventBSS,p,n,announcement.bss.rssi);
    else if(c->coverage.running)++c->coverage.missingChannel;
    unsigned slot=0;
    if(c->cache.observe(announcement.bss,&slot,announcement.power))
        setProperty("Ath9kControlBSSEvictions",c->cache.evictions,64);
    if(slot==c->cache.capacity)return;
    if(c->coverage.running)c->coverage.refreshedSlots[slot/32]|=1U<<(slot%32);
    if(announcement.missingChannel)return;
    auto *visit=_advanced?_advanced->background:nullptr;
    const auto &home=visit?visit->station:r->station;
    if(c->profileValid)c->coexist.beacon(p,n,c->channel,Ath9k::ChannelSpec{home.config.channel,home.config.secondary},now,
        W::equal(announcement.bss.bssid,home.config.bssid,6));
    ++c->beaconCounter;c->lastBeaconAt=now;
    const bool selected=c->profileValid&&W::equal(p+10,c->profile.bssid,6)&&
        W::equal(announcement.bss.bssid,c->profile.bssid,6)&&c->channel==c->profile.channel&&
        !(p[1]&0xc7U)&&!(p[22]&15U);
    // The first beacon on the new channel can already carry the next CSA.
    // Ordinary background scans must never change the home transaction.
    const bool target=visit&&visit->phase==Ath9kBackgroundState::ChannelSwitch&&selected&&
        p[0]==0x80&&c->channel==home.config.channel&&r->stationConfigured&&
        W::equal(announcement.bss.bssid,home.config.bssid,6);
    if(target)visit->targetBeacon=true;
    bool applyPower=false;
    if(selected&&(!visit||target)&&!c->scan&&!c->cancel&&r->stationConfigured&&
       announcement.power.sameCountry(c->country)){
        const auto &hint=announcement.power;
        if(!hint.ceiling){r->txBlocked=true;controlFailure("bss-power-prohibited");return;}
        const auto limit=hint.forWidth(home.config.secondary);
        if(!limit)c->profile.flags&=~uint32_t(Ath9kHT40Plus|Ath9kHT40Minus);
        const auto effective=limit?limit:hint.ceiling;
        // Relax only a complete same-AP beacon. Reprogram via the normal
        // regulated channel plan, never by editing a live TX descriptor.
        const bool refresh=limit&&p[0]==0x80&&!visit&&r->stationLink&&
            !c->pending&&!c->waiting&&!c->csaPending&&!announcement.csa&&!announcement.quietElement&&
            hint.replaces(c->powerSources)&&c->requestedPower>c->profile.powerLimitTwiceDb;
        c->powerSources|=hint.sources;
        if(refresh){
            const auto raised=c->cache.cappedPower(c->profile.bssid,c->channel,c->country,now,
                                                   c->requestedPower,home.config.secondary);
            if(raised>c->profile.powerLimitTwiceDb&&raised<=effective){
                c->profile.powerLimitTwiceDb=raised;
                applyPower=true;
            }
        }
        if(!limit||effective<c->profile.powerLimitTwiceDb){
            if(effective<c->profile.powerLimitTwiceDb)c->profile.powerLimitTwiceDb=effective;
            applyPower=true;
        }
    }
    if(!selected||(!applyPower&&p[0]!=0x80))return;
    if(!announcement.csa&&!announcement.quietElement&&p[0]==0x80&&c->profileValid&&r->stationConfigured&&r->station.config.secondary&&
       !(_advanced&&_advanced->background)&&c->channel==c->profile.channel&&
       Ath9k::RadioDiscovery::same(announcement.bss.bssid,c->profile.bssid,6)){
        const unsigned requested=r->station.config.secondary>0?16U:32U;
        if(!(announcement.bss.flags&requested)){
            c->csaPending=false;c->csaLimit=255;
            // The AP has withdrawn the extension channel. Inhibit wide TX
            // immediately and reconnect through a fresh, regulated HT20 plan.
            r->txBlocked=true;
            if(r->txInFlight&&!stopStationTX(false)){controlFailure("ht40-withdrawal-tx-stop-failed");return;}
            c->profile.flags&=~uint32_t(Ath9kHT40Plus|Ath9kHT40Minus);
            if(r->station.config.externalMLME){
                // Retune on the controller timer after the RX drain.
                c->csaPending=true;c->csaChannel=c->channel;c->csaAt=now;
                (void)armControlTimer(1);
            }else{c->pending=true;c->phase=Ath9kPreparing;}
            return;
        }
    }
    if(c->scan||c->pending||c->cancel||(visit&&!target)||((c->waiting||!r->stationLink)&&!applyPower&&!target))return;
    if(p[0]==0x80&&announcement.csa&&(announcement.nextChannel!=c->channel||announcement.quiet)){
        const auto ch=announcement.nextChannel;
        if(home.config.secondary&&announcement.hasHTOperation&&
           !(announcement.bss.flags&(home.config.secondary>0?16U:32U))){
            c->profile.flags&=~uint32_t(Ath9kHT40Plus|Ath9kHT40Minus);
            applyPower=true; // stop TX without replacing or advancing this CSA
        }
        const auto when=now+Ath9k::RadioDiscovery::switchDelayMs(announcement.count,home.beaconIntervalTU);
        if(!c->csaPending||c->csaChannel!=ch){c->csaAt=when;c->csaLimit=255;}
        else if(when<c->csaAt)c->csaAt=when;
        if(announcement.nextPower.sameCountry(c->country)&&announcement.nextPower.ceiling<c->csaLimit)
            c->csaLimit=announcement.nextPower.ceiling;
        c->csaPending=true;c->csaChannel=ch>=1&&ch<=13&&(c->txMask&(1U<<(ch-1)))?ch:0;
    }else if(p[0]==0x80&&c->csaPending&&!announcement.quietElement){
        c->csaPending=false;c->csaLimit=255;applyPower=applyPower||c->csaQuiet;
    }
    if(applyPower&&!c->csaPending){
        c->csaPending=true;c->csaChannel=c->channel;c->csaLimit=255;c->csaAt=now;
        if(!r->stationLink&&!target){
            if(r->station.config.externalMLME){controlFailure("power-reauth-required");return;}
            c->waiting=false;
        }
    }
    if(!c->csaPending)return;
    if((applyPower||announcement.quiet)&&!c->csaQuiet){
        c->csaQuiet=true;r->txBlocked=true;
        if(!stopStationTX()||!setStationACKPolicy(false)){controlFailure("csa-quiet-stop-failed");return;}
    }
    (void)armControlTimer(1);
}

void Ath9kPCIDevice::controlPowerSuspend(){
    abortBackgroundScan(Ath9kScanSuspended,"system-suspend");
    auto *c=_control;if(!c||!c->owned)return;
    c->wakeReconnect=c->profileValid&&c->phase!=Ath9kIdle;
    if(_advanced&&_advanced->active){invalidateExternalAssociation(4,nullptr,0,"system-suspend");
        c->wakeReconnect=false;c->profileValid=false;AthSecurity::wipe(&c->profile,sizeof(c->profile));}
    if(c->scan)finishControlScan(Ath9kScanSuspended,"system-suspend");
    c->phase=Ath9kSleeping;c->scan=c->pending=c->waiting=c->cancel=c->csaPending=false;
    c->initialRadioDeadline=c->scanHoldDeadline=0;
    c->timer->cancelTimeout();c->timer->disable();
}
void Ath9kPCIDevice::controlPowerResume(){
    auto *c=_control;if(!c)return;
    if(!c->owned){if(_operationalRecoverable)(void)resumeOperationalRX();return;}
    if(_systemSleeping||!_devicePowerOn||_serviceStopping)return;
    if(c->wakeReconnect&&c->profileValid){c->wakeReconnect=false;c->pending=true;c->phase=Ath9kPreparing;
        c->error[0]=0;(void)armControlTimer();}
    else c->phase=Ath9kIdle;
    resumeAdvancedScan();
}
void Ath9kPCIDevice::stopControl(){
    if(!_control)return;
    uint32_t stop=~0U;
    if(_iqWorkLoop)(void)_iqWorkLoop->runAction(controlAction,this,&stop);
    if(_control->timer){
        if(_control->attached&&_iqWorkLoop)_iqWorkLoop->removeEventSource(_control->timer);
        _control->timer->release();_control->timer=nullptr;_control->attached=false;}
}
void Ath9kPCIDevice::releaseControl(){abortBackgroundScan();delete _advanced;_advanced=nullptr;delete _control;_control=nullptr;}

IOReturn Ath9kPCIDevice::controlRequest(uint32_t selector,const Ath9kControlRequest &request,Ath9kControlReply &reply){
    return _iqWorkLoop?_iqWorkLoop->runAction(controlAction,this,&selector,
        const_cast<Ath9kControlRequest *>(&request),&reply):kIOReturnNotReady;
}

IOReturn Ath9kPCIDevice::channelPlanAction(OSObject *owner,void *output,void *,void *,void *){
    auto *d=static_cast<Ath9kPCIDevice *>(owner);
    if(d->_serviceStopping)return kIOReturnNotAttached;
    if(!output)return kIOReturnBadArgument;
    auto &plan=*static_cast<Ath9kChannelPlan *>(output);
    plan={ATH9K_CHANNEL_PLAN_ABI,sizeof(plan),d->_resetGeneration,0,0,0};
    if(d->_familyStation)d->familyChannelPlan(plan);
    else if(d->_control){
        if(!d->_control->channelsPrepared)d->refreshControlChannels(kScanPowerTwiceDb);
        plan.rxMask=d->_control->rxMask;
        plan.txMask=d->_control->txMask;
        const auto caps=Ath9kRuntime::ht9287Capabilities(d->_boardCalibration.opCapFlags);
        if(caps&Ath9kCapHT20)plan.bandCapabilities|=Ath9kBand2GHzHT20;
        if(caps&Ath9kCapHT40)plan.bandCapabilities|=Ath9kBand2GHzHT40;
    }else return kIOReturnNotReady;
    return kIOReturnSuccess;
}

IOReturn Ath9kPCIDevice::linkInfoAction(OSObject *owner,void *output,void *,void *,void *){
    auto *d=static_cast<Ath9kPCIDevice *>(owner);
    if(d->_serviceStopping)return kIOReturnNotAttached;
    if(!output)return kIOReturnBadArgument;
    if(!d->_devicePowerOn||d->_systemSleeping||d->_recoveryUncertain)return kIOReturnNotReady;
    auto &info=*static_cast<Ath9kLinkInfo *>(output);
    info=Ath9kLinkInfo();
    info.version=ATH9K_LINK_INFO_ABI;info.size=sizeof(info);info.generation=d->_resetGeneration;
    if(d->_familyStation)return d->familyLinkInfo(info);

    const auto *r=d->_passiveRX;
    const auto *c=d->_control;
    const auto *a=d->_advanced;
    if(!r||!c||c->cancel||c->disconnectTXPending||!r->active||!r->stationLink||!r->stationConfigured||
       r->station.phase!=W::Phase::Associated||d->_passivePowerBlocked||r->rfKillBlocked||r->retainedForSafety||
       (r->security&&!r->security->authorized)||
       (a&&(a->roamHold||(a->background&&a->background->detached))))return kIOReturnNotReady;
    const auto &station=r->station;
    info.channel=station.config.channel;
    info.channelWidthMHz=station.ht40Active&&d->_iqIntegratedReport.asyncIQ.ht40?40:20;
    info.rxRateKbps=r->linkRXRateKbps;info.txRateKbps=r->linkTXRateKbps;
    memcpy(info.bssid,station.config.bssid,sizeof(info.bssid));
    return kIOReturnSuccess;
}

IOReturn Ath9kPCIDevice::controlAction(OSObject *owner,void *sel,void *input,void *output,void *){
    auto *d=static_cast<Ath9kPCIDevice *>(owner);auto *c=d->_control;
    // Existing UserClients retain the owner/workloop through provider stop.
    // Their error must be terminal even after the control state is released.
    if(!sel)return kIOReturnBadArgument;
    const auto selector=*static_cast<uint32_t *>(sel);
    if(selector==~0U&&c){d->abortBackgroundScan();c->timer->cancelTimeout();c->timer->disable();
        c->pending=c->waiting=c->scan=false;AthSecurity::wipe(&c->profile,sizeof(c->profile));c->profileValid=false;
        return kIOReturnSuccess;}
    if(d->_serviceStopping)return kIOReturnNotAttached;
    if(d->_familyStation)return d->familyRequest(selector,input,output);
    if(!c)return kIOReturnNotReady;
    if(selector!=Ath9kGetStatus&&d->_advanced&&d->_advanced->active&&!d->_advanced->bridgingLegacy)return kIOReturnBusy;
    if(c->disconnectTXPending&&selector!=Ath9kGetStatus&&selector!=Ath9kDisconnect&&selector!=Ath9kForget)return kIOReturnBusy;
    if(d->_serviceStopping||!input||!output)return kIOReturnNotAttached;
    if(c->legacy&&!c->owned&&d->_passiveRX&&d->_passiveRX->stationRequested){
        auto *r=d->_passiveRX;const auto &cfg=r->station.config;
        if(cfg.ssidLength&&(!cfg.secure||r->security)){
            auto &p=c->profile;bzero(&p,sizeof(p));p.version=ATH9K_CONTROL_ABI;p.size=sizeof(p);
            p.flags=Ath9kAutoReconnect|(cfg.htEnabled?Ath9kHT20:0)|(cfg.powerSave?Ath9kPowerSave:0)|(cfg.amsduEnabled?Ath9kTXAMSDU:0);p.channel=cfg.channel;
            p.security=cfg.secure?Ath9kWPA2PSK:Ath9kOpen;p.ssidLength=cfg.ssidLength;
            memcpy(p.ssid,cfg.ssid,cfg.ssidLength);memcpy(p.bssid,cfg.bssid,6);memcpy(p.country,c->country,2);
            const auto *limit=OSDynamicCast(OSNumber,d->getProperty("Ath9kStationPowerLimitTwiceDb"));
            p.powerLimitTwiceDb=limit!=nullptr?limit->unsigned32BitValue():63;
            c->requestedPower=p.powerLimitTwiceDb;c->powerSources=0;
            if(cfg.secure)memcpy(p.pmk,r->security->pmk,32);
            c->profileValid=Ath9k::RadioDiscovery::validProfile(p);c->channel=cfg.channel;
            c->connectedOnce=r->stationLink;
            c->phase=r->stationLink?Ath9kConnected:r->active?Ath9kConnecting:Ath9kIdle;
        }
    }
    const auto &q=*static_cast<Ath9kControlRequest *>(input);
    if(selector>Ath9kCancelScan||q.version!=ATH9K_CONTROL_ABI||q.size!=sizeof(q))return kIOReturnBadArgument;
    const int page=Ath9kReadScanPage(&q,selector,d->_resetGeneration,c->scanSerial,c->serial,c->country);
    if(page<0)return page==-2?kIOReturnNotReady:kIOReturnBadArgument;
    if(selector!=Ath9kGetStatus&&q.expectedGeneration&&q.expectedGeneration!=d->_resetGeneration)return kIOReturnNotReady;
    if(selector!=Ath9kGetStatus){
        const bool sleeping=d->_systemSleeping||!d->_devicePowerOn||d->_passivePowerBlocked;
        if(sleeping){
            if(selector!=Ath9kDisconnect&&selector!=Ath9kForget)return kIOReturnNotReady;
            d->cancelControlScan();
            AthSecurity::wipe(&c->profile,sizeof(c->profile));c->profileValid=false;c->wakeReconnect=false;
            c->owned=true;c->cancel=c->pending=c->waiting=c->scan=false;c->phase=Ath9kSleeping;++c->serial;
            if(d->_passiveRX){d->_passiveRX->station.disable();d->_passiveRX->stationRequested=false;
                if(d->_passiveRX->security){d->_passiveRX->security->forget();d->_passiveRX->hardwareKeys.invalidate();}}
        }else{
        if((c->pending||c->waiting||c->scan||c->cancel)&&selector!=Ath9kDisconnect&&selector!=Ath9kForget&&selector!=Ath9kCancelScan)
            return kIOReturnBusy;
        if(selector!=Ath9kDisconnect&&selector!=Ath9kForget&&selector!=Ath9kCancelScan&&
           (d->_recoveryUncertain||!d->_devicePMRegistered||!d->_passiveRX||!d->_passiveRX->txMapped))return kIOReturnNotReady;
        if(selector==Ath9kSetCountry||selector==Ath9kConnect){
            const char country[]={q.country[0],q.country[1],0};
            if(!Ath9k::Regulatory::country(country))return kIOReturnBadArgument;
            if(selector==Ath9kSetCountry&&(c->profileValid||d->passiveRXActive()))return kIOReturnBusy;
            if(selector==Ath9kConnect){
                if(!Ath9k::RadioDiscovery::validProfile(q))return kIOReturnBadArgument;
                if(c->cache.provisional(q.bssid,integratedNowMs(d)))return kIOReturnNotReady;
                if(!Ath9kRuntime::allowed9287HT(d->_boardCalibration.opCapFlags,q.flags&Ath9kHT20,
                    q.flags&(Ath9kHT40Plus|Ath9kHT40Minus)))return kIOReturnUnsupported;
                auto decision=Ath9k::Regulatory::decide(d->_boardCalibration.regulatoryDomain[0],country,Ath9k::ChannelSpec{uint8_t(q.channel),int8_t(q.flags&Ath9kHT40Plus?1:q.flags&Ath9kHT40Minus?-1:0)},q.powerLimitTwiceDb);
                if(decision.result!=Ath9k::Regulatory::Result::Ready)return kIOReturnNotPermitted;
                if(Ath9k::AR9287Regulatory::passive(d->_boardCalibration,country,q.channel,c->channelPlan)!=
                    Ath9k::AR9287PowerControl::Result::OK)return kIOReturnNotPermitted;
                if(Ath9k::AR9287Regulatory::prepare(d->_boardCalibration,country,q.channel,q.powerLimitTwiceDb,decision,c->channelPlan,int8_t(q.flags&Ath9kHT40Plus?1:q.flags&Ath9kHT40Minus?-1:0))!=
                    Ath9k::Regulatory::Result::Ready)return kIOReturnNotPermitted;
                AthSecurity::wipe(&c->profile,sizeof(c->profile));c->profile=q;c->profileValid=true;c->legacy=false;
                c->requestedPower=q.powerLimitTwiceDb;c->powerSources=0;
                c->pending=true;c->scan=false;c->roamAttempts=0;c->error[0]=0;c->phase=Ath9kPreparing;
                c->connectedOnce=false;c->connectionStage=Ath9kConnectionStage::Radio;
                c->linkLostSince=c->lastRoam=0;
                d->removeProperty("Ath9kControlLastError");
                d->removeProperty("Ath9kControlInitialRadioFailure");
                d->removeProperty("Ath9kStationLastSecurityFailure");
            }
            if(memcmp(c->country,country,2))c->cache.clear();
            memcpy(c->country,country,3);
        }
        d->refreshControlChannels(c->profileValid?c->profile.powerLimitTwiceDb:kScanPowerTwiceDb);
        if(selector==Ath9kScan){
            if(q.flags&~uint32_t(Ath9kScanActive|Ath9kScanBackground)||q.ssidLength>32)return kIOReturnBadArgument;
            if(q.flags&Ath9kScanBackground){
                // A stale linked snapshot must never start a destructive foreground scan.
                if(!d->_passiveRX||!d->_passiveRX->stationLink||c->phase!=Ath9kConnected)return kIOReturnNotReady;
                if(!d->_advanced){d->_advanced=new Ath9kAdvancedState;if(!d->_advanced)return kIOReturnNoMemory;}
                if(!d->startBackgroundScan((q.flags&Ath9kScanActive)!=0,q.ssid,q.ssidLength))return kIOReturnBusy;
                // Only an explicit, untargeted menu refresh may recheck a channel.
                d->_advanced->background->repeatSparse=!(q.flags&Ath9kScanActive)&&!q.ssidLength;
                ++c->serial;uint32_t status=Ath9kGetStatus;return controlAction(d,&status,input,output,nullptr);
            }
            c->activeScan=Ath9k::ActiveScan::State();c->activeScan.requested=(q.flags&Ath9kScanActive)!=0;
            c->scanCancelled=c->scanPassiveFallback=false;
            c->singleChannelScan=false;
            c->activeScan.length=uint8_t(q.ssidLength);memcpy(c->activeScan.ssid,q.ssid,q.ssidLength);
            if(!c->rxMask)return kIOReturnNotPermitted;
            c->restore=c->profileValid&&(c->phase==Ath9kConnected||c->phase==Ath9kConnecting);
            const auto start=integratedNowMs(d);
            const bool menu=c->activeScan.requested&&!q.ssidLength&&!c->restore&&
                !(d->_advanced&&d->_advanced->bridgingLegacy);
            c->coverage.begin(start,false,menu);
            c->scan=c->pending=true;c->scanDeadline=start+90000;c->remainingMask=c->rxMask;c->cache.clear();c->roaming=false;
            c->csaPending=false;c->error[0]=0;c->phase=Ath9kPreparing;
        }
        if(selector==Ath9kDisconnect||selector==Ath9kForget)d->beginVoluntaryDisconnect(3);
        if(selector==Ath9kCancelScan)d->cancelControlScan();
        auto *r=d->_passiveRX;
        const bool idleCancel=selector==Ath9kCancelScan&&c->scan&&!c->restore;
        if((selector==Ath9kDisconnect||selector==Ath9kForget||idleCancel)&&
           d->_resetReinitPending&&r&&!r->active&&!r->lease&&r->engine.stopped&&
           !r->retainedForSafety&&!d->_recoveryUncertain){
            // The reset is already proved and INI has not started. Cancel on
            // this workloop turn, before the IQ timer can re-enable RX. Once
            // INI is in progress, the ordinary short AGC/NF stop policy applies.
            (void)stopIntegratedIQAction(d,nullptr,nullptr,nullptr,nullptr);
            r->dmaResetRestartPending=false;
            if(idleCancel)c->cancel=true;
        }
        c->owned=true;++c->serial;
        if(selector!=Ath9kSetCountry&&!d->armControlTimer(1))return kIOReturnError;
        d->setProperty("Ath9kControlCredentialSource",c->legacy?"legacy-plist-opt-in":"userspace-pmk-volatile");
        }
    }
    auto &reply=*static_cast<Ath9kControlReply *>(output);bzero(&reply,sizeof(reply));
    reply.version=ATH9K_CONTROL_ABI;reply.size=sizeof(reply);reply.generation=d->_resetGeneration;
    reply.requestSerial=c->serial;reply.scanSerial=c->scanSerial;reply.phase=c->phase;
    const auto *visit=d->_advanced?d->_advanced->background:nullptr;
    const bool switching=visit&&visit->phase==Ath9kBackgroundState::ChannelSwitch;
    // A full background retune uses Preparing while the home link is held.
    const bool homeHeld=visit&&!switching&&c->phase==Ath9kPreparing&&!d->_recoveryUncertain&&
        !d->_systemSleeping&&!d->_passivePowerBlocked&&d->_networkEnabled&&d->_passiveRX&&
        !d->_passiveRX->retainedForSafety&&!d->_passiveRX->rfKillBlocked;
    reply.channel=c->channel;reply.scanning=c->scan||(visit&&!switching);reply.linkUp=d->_passiveRX&&d->_passiveRX->stationLink&&!c->cancel&&
        ((c->phase==Ath9kConnected&&!c->pending)||homeHeld||switching||(d->_advanced&&d->_advanced->roamHold));
    const auto *r=d->_passiveRX;
    reply.iqValid=r&&r->active&&!r->retainedForSafety&&!d->_recoveryUncertain&&
        !d->_passivePowerBlocked&&d->_devicePowerOn&&!d->_systemSleeping&&
        d->_iqIntegratedReport.iqValid&&d->_iqIntegratedReport.asyncIQ.report.iqValid;
    reply.pmOn=d->_devicePowerOn&&!d->_systemSleeping;
    reply.capabilities=Ath9kCapRegulatoryPower|Ath9kCapScan|Ath9kCapConnect|Ath9kCapWPA2|Ath9kRuntime::ht9287Capabilities(d->_boardCalibration.opCapFlags)|Ath9kCapCSA|Ath9kCapControlledRoam|Ath9kCapPowerSave|Ath9kCapActiveScan|Ath9kCapHardwareCCMP|Ath9kCapHardwareRXCCMP|Ath9kCapExternalSecurity|Ath9kCapBackgroundScan|Ath9kCapContinuousRoam;
    const unsigned ceiling=c->profileValid?c->profile.powerLimitTwiceDb:kScanPowerTwiceDb;
    if(!c->channelsPrepared||c->preparedPowerLimit!=ceiling)d->refreshControlChannels(ceiling);
    reply.rxChannelMask=c->rxMask;reply.txChannelMask=c->txMask;
    c->cache.page(reply,unsigned(page));
    memcpy(reply.country,c->country,2);reply.csaCount=c->csaCount;reply.roamCount=c->roamCount;
    if(c->profileValid){reply.ssidLength=c->profile.ssidLength;memcpy(reply.ssid,c->profile.ssid,reply.ssidLength);
        memcpy(reply.bssid,c->profile.bssid,6);reply.secure=c->profile.security==Ath9kWPA2PSK;
        reply.powerLimitTwiceDb=c->profile.powerLimitTwiceDb;}
    copyText(reply.phaseName,sizeof(reply.phaseName),phaseName(c->phase));copyText(reply.lastError,sizeof(reply.lastError),c->error);
    return kIOReturnSuccess;
}
