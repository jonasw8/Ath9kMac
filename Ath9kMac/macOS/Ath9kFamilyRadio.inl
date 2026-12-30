// Included once after the private station class in Ath9kPCIFamilies.cpp.

inline void Ath9kFamilyStation::masksFor(const char *locale,uint64_t &receive,uint64_t &transmit) const
{
    receive=transmit=0;
    if(shared9287){
        Ath9k::AR9287Regulatory::Coverage c;
        Ath9k::AR9287Regulatory::coverage(owner._boardCalibration,locale,40,c,plan9287);
        receive=c.rx;transmit=c.tx;
        return;
    }
    if(board.band2GHz){
        const auto decision=Regulatory::decide(board.domain,locale,1,20);
        receive=decision.rxMask;
        transmit=decision.txMask;
    }
    if(board.band5GHz){
        const auto decision=Regulatory::decide5GHz(board.domain,locale,{36,0},20);
        receive|=uint64_t(decision.rxMask5GHz)<<Ath9kChannels2GHz;
        transmit|=uint64_t(decision.txMask5GHz)<<Ath9kChannels2GHz;
    }
}

inline Regulatory::Decision Ath9kFamilyStation::permission(const char *locale,const Ath9k::ChannelSpec &spec,unsigned power)const
{
    if(shared9287){
        Regulatory::Decision d;
        Ath9k::AR9287Regulatory::prepare(owner._boardCalibration,locale,spec.primary,power,d,plan9287,spec.secondary);
        return d;
    }
    if(spec.primary>Ath9kChannels2GHz&&board.band5GHz)
        return Regulatory::decide5GHz(board.domain,locale,spec,power);
    if(spec.primary<=Ath9kChannels2GHz&&board.band2GHz)
        return Regulatory::decide(board.domain,locale,spec,power);
    Regulatory::Decision denied;
    denied.result=Regulatory::Result::InvalidChannel;
    return denied;
}

inline Regulatory::Decision Ath9kFamilyStation::joinPermission(const char *locale,const Ath9k::ChannelSpec &spec,
    unsigned power,const uint8_t *bssid,const uint8_t *ssid,unsigned length)const
{
    if(!Ath9kChannelIsDFS(spec.primary))return permission(locale,spec,power);
    const auto t=now();
    if(dfsEnabled()&&!memcmp(locale,country,2)&&Station::unicast(bssid)&&!spec.wide()){
        for(unsigned i=0;i<cache.count;++i){
            const auto &b=cache.entries[i];
            if(dfs.candidate(b,t)&&dfs.matches(b,spec.primary,bssid,ssid,length))
                return Regulatory::decide5GHz(board.domain,locale,spec,power,true);
        }
    }
    Regulatory::Decision denied;
    denied.result=Regulatory::Result::PassiveOnly;
    return denied;
}

inline int8_t Ath9kFamilyStation::requestedSecondary(uint32_t flags)
{
    return flags&Ath9kHT40Plus?1:flags&Ath9kHT40Minus?-1:0;
}

inline bool Ath9kFamilyStation::armReceive(bool listenOnly)
{
    if(!busMaster(true))return false;
    if(board.enhanced){
        if(!ath_family_rx_arm_edma(hal))return false;
        for(unsigned i=0;i<rxHigh.count;++i)if(!ath_family_rx_push(hal,rxAddress[i],true))return false;
        for(unsigned i=0;i<rxLow.count;++i)if(!ath_family_rx_push(hal,rxAddress[rxLow.first+i],false))return false;
    }
    return ath_family_rx_start(hal,descAddress[0],listenOnly);
}

inline bool Ath9kFamilyStation::startDeliveryIRQ()
{
    if(irqAttached&&!pollingFallback){
        const bool lineEnabled=!intx||(!(owner._pci->configRead16(kIOPCIConfigCommand)&0x400U)&&
            (!board.ar9565||!pollingPCIMSIError()));
        irqDeliveryVerified=false;
        if(lineEnabled&&ath_family_irq_enable(hal,intx)){
            irqEnabled=true;
            if(board.ar9485)owner.setProperty("Ath9kFamilyIRQMode",intx?"intx":"msi");
            __atomic_store_n(&intxArmed,intx,__ATOMIC_RELEASE);
            irq->enable();
            return true;
        }
        return fallbackToPolling("polling-after-irq-unavailable");
    }
    return ath_family_irq_polling(hal);
}

inline const char *Ath9kFamilyStation::tune(uint8_t next,bool stationRequested,bool preserve)
{
    const unsigned previousPower=stationPower;
    constexpr const char *resetFailure="family-channel-reset";
    if(!stopDMA()||!memoryOnly(this))return resetFailure;
    if(msi9485&&pollingFallback){
        // Retire an unresponsive message vector only on the workloop
        // with DMA idle and BME off. PCI MSI ownership stays with IOKit.
        owner._iqWorkLoop->removeEventSource(irq);
        irqAttached=false;irq->release();irq=nullptr;msi9485=false;
        if(!busMaster(false)||!ath_family_configure_msi(hal,false))return resetFailure;
        if(const char *reason=pollingPCIMSIError())return reason;
    }
    if(!preserve)clearSoftware();
    else {
        if(csaResuming){
            csaTXDrops+=txCount+txInFlight;
            if(txCount||txInFlight)for(unsigned tid=0;tid<8;++tid)
                if(blockAck.transmit(tid).active)csaResetTXBA|=uint16_t(1U<<tid);
            clearTXAfterStop();
            reorder.dropPending();
            fragments.reset();
            htRates.reset();
        }
        calibrated=acking=edcaCurrent=false;
        forgetHardwareKeyState();
        nfMeasurementDeadline=nfLoadDeadline=nfLoadStartedMs=0;nfState="idle";
        rxHigh.continuationBytes=rxLow.continuationBytes=0;
    }
    const bool ht=stationRequested&&supportsHT(next)&&(profile.flags&Ath9kHT20);
    auto wanted=ht&&!forceHT20?requestedSecondary(profile.flags):int8_t(0);
    const auto regulatoryTime=now();
    if(stationRequested&&wanted&&!cache.cappedPower(profile.bssid,next,country,regulatoryTime,
        profile.powerLimitTwiceDb,wanted)){
        wanted=0;forceHT20=true;++regulatoryNarrowings;
    }
    const Ath9k::ChannelSpec spec{next,wanted};
    const auto limit=stationRequested?cache.cappedPower(profile.bssid,next,country,regulatoryTime,profile.powerLimitTwiceDb,wanted,&powerSources):40U;
    if(stationRequested&&!limit)return "family-bss-power-prohibited";
    const bool managed=stationRequested&&Ath9kChannelIsDFS(next);
    const auto decision=managed?joinPermission(country,spec,limit,profile.bssid,profile.ssid,profile.ssidLength):
        permission(country,spec,limit);
    if(stationRequested)owner.setProperty("Ath9kStationBSSPowerLimitTwiceDb",limit,32);
    if(!(rxMask&Ath9kChannelBit(next))||
       (stationRequested&&decision.result!=Regulatory::Result::Ready))return resetFailure;
    if(stationRequested){
        if(!decision.powerLimit||decision.powerLimit>limit)return "family-station-power-limit";
        // Keep the BSS ceiling across background visits and sleep, even
        // if the scan cache expires or the same BSSID is seen off-channel.
        profile.powerLimitTwiceDb=limit;
    }
    scanProbe.channel();
    const bool away=preserve&&!stationRequested&&background.phase==Visit::SleepNotice;
    scanTX=!managed&&(scan||(away&&(txMask&Ath9kChannelBit(next))))&&scanProbe.requested&&
        decision.result==Regulatory::Result::Ready&&decision.powerLimit;
    if(away&&scanProbe.requested&&!scanTX)background.passiveFallback=true;
    const bool shortVisit=preserve&&!scanTX&&board.ar9485&&!csaResuming&&!spec.secondary&&station.htActive&&
        !station.config.secondary&&(background.phase==Visit::SleepNotice||background.phase==Visit::Away)&&
        owner.getProperty("Ath9kAR9485ExperimentalFastScan")==kOSBooleanTrue;
    auto *bytes=static_cast<uint8_t *>(memory->getBytesNoCopy());
    memset(bytes,0,kMCIOffset);
    memset(bytes+kMCIOffset,0xfe,kBufferBytes);
    if(!board.enhanced){
        for(unsigned i=0;i<kLegacyRXSlots;++i)
            if(!ath_family_rx_descriptor(bytes+i*kDescriptorBytes,i+1<kLegacyRXSlots?descAddress[i+1]:0,rxAddress[i]))return "family-legacy-rx-address";
        rxLow.reset(0,kLegacyRXSlots);rxHigh.reset(0,0);
        hold=kNoSlot;tail=kLegacyRXSlots-1;
    }else{
        rxHigh.reset(0,board.rxHigh);rxLow.reset(board.rxHigh,board.rxLow);
    }
    if(dma->synchronize(kIODirectionOut)!=kIOReturnSuccess)return resetFailure;
    OSSynchronizeIO();
    const auto power=stationRequested||scanTX?decision.powerLimit:0;
    if(shared9287){
        if(!power&&Ath9k::AR9287Regulatory::passive(owner._boardCalibration,country,next,plan9287)
            !=Ath9k::AR9287PowerControl::Result::OK)return resetFailure;
        if(!owner._boardCalibration.openLoop&&(!plan9287.closedLoop||plan9287.registers.count<2||
           plan9287.registers.entries[1].offset!=Ath9k::AR9287PowerControl::kGainBoundary||
           !ath_family_9287_closed(hal,spec.centerMHz(),plan9287.registers.entries[1].bits,plan9287.pdadc)))
            return resetFailure;
        owner.setProperty("Ath9kStationAppliedPowerLimitTwiceDb",uint64_t(power),32);
    }
    bool fast=false;
    const bool waitForRX=shared9287&&stationRequested&&!preserve;
    const int result=waitForRX?ath_family_tune_9287_station(hal,spec.controlMHz(),ht,spec.secondary,decision.cfgCTL,power,statusAddress):
        managed?ath_family_tune_dfs_client(hal,spec.controlMHz(),ht,decision.cfgCTL,power,statusAddress,profile.bssid):
        shortVisit?ath_family_tune_background(hal,spec.controlMHz(),decision.cfgCTL,power,statusAddress,&fast):
        ath_family_tune(hal,spec.controlMHz(),ht,spec.secondary,decision.cfgCTL,power,statusAddress);
    owner.setProperty("Ath9kFamilyHALResetResult",static_cast<UInt64>(uint32_t(result)),32);
    owner.setProperty("Ath9kFamilyHALResetErrno",unsigned(-result),32);
    owner.setProperty("Ath9kFamilyHALResetChannel",next,8);
    if(result)return resetFailure;
    peerSignalAt=0;radioLoad={};
    stationPower=stationRequested?power:0;
    if(preserve&&csaResuming&&!csaMoved&&previousPower&&stationPower>previousPower)
        ++powerRestorations;
    if(board.ar9485){
        if(const char *reason=pollingPCIMSIError())return reason;
    }
    // A fast channel change keeps the EDMA status ring cursor. A full
    // reset rewinds both software and hardware to slot zero.
    if(!fast)txStatusIndex=0;
    if(shortVisit){if(fast)++backgroundFastChanges;else ++backgroundFastFallbacks;}
    if(stationRequested&&!preserve){
        Station::Config cfg;
        memcpy(cfg.mac,board.mac,6);memcpy(cfg.bssid,profile.bssid,6);
        memcpy(cfg.ssid,profile.ssid,profile.ssidLength);cfg.ssidLength=uint8_t(profile.ssidLength);
        cfg.enabled=true;cfg.secure=profile.security==Ath9kWPA2PSK;cfg.channel=next;cfg.htEnabled=ht;
        cfg.externalMLME=external&&external->active;
        cfg.externalSAE=cfg.externalMLME&&external->security==Ath9kSecuritySAE;
        cfg.powerSave=powerSupported()&&(profile.flags&Ath9kPowerSave);
        cfg.uapsd=cfg.powerSave&&owner.getProperty("Ath9kUAPSD")==kOSBooleanTrue;
        cfg.amsduEnabled=txAMSDUSupported()&&ht&&(profile.flags&Ath9kTXAMSDU);
        cfg.secondary=spec.secondary;cfg.dfsPower=managed?uint8_t(power):0;
        cfg.allowTKIPGroup=true;
        const auto htProfile=Ath9kHTRadioProfile(board.rxChains,board.txChains,board.shortGI20,board.enhanced,
            largeReceiveWindow(),board.rxLDPC,board.rxSTBC);
        cfg.setHTProfile(htProfile);
        if(!station.configure(cfg))return resetFailure;
        if(cfg.secure){
            security=new Ath9kSecuritySession;
            if(!security)return resetFailure;
            security->external=cfg.externalMLME;
            if(!security->external)memcpy(security->pmk,profile.pmk,sizeof(security->pmk));
        }
        configured=true;
    }
    channel=next;secondary=spec.secondary;programmedAid=0;
    armed=true;
    if(!armReceive(!stationRequested))return resetFailure;
    surveyMode=AthSurveyOff;
    dfs.reset();
    if(managed){
        const auto *rules=Regulatory::country(country);
        surveyMode=ath_family_survey(hal,false,true);
        if(!rules||!rules->dfs||surveyMode!=AthSurveyRadar)return "family-dfs-monitor-unavailable";
        radarDetector.begin(rules->dfs);++radarDwells;
        dfs.tune(next,power,now());
    }
    if(scan&&!stationRequested&&!preserve&&!scanTX){
        streamingFFT=owner.getProperty("Ath9kSpectralStream")==kOSBooleanTrue;
        surveyMode=ath_family_survey_stream(hal,owner.getProperty("Ath9kSpectralScan")==kOSBooleanTrue,
            (observeScan||dfsEnabled()||owner.getProperty("Ath9kPassiveRadar")==kOSBooleanTrue),streamingFFT);
        if(surveyMode<0)return resetFailure;
        if(surveyMode==AthSurveyFFT)++spectralRuns;
        if(surveyMode==AthSurveyRadar){
            const auto *rules=Regulatory::country(country);
            radarDetector.begin(rules?rules->dfs:0);++radarDwells;
        }
    }
    traceLatched=false;
    strongRuns=0;strongAt=0;
    running=true;
    if(!startDeliveryIRQ())return resetFailure;
    ++owner._resetGeneration;
    stationPowerGeneration=owner._resetGeneration;
    firstTXPowerChecked=false;
    owner.setProperty("Ath9kRecoveryState",runningState());
    const auto t=now();
    health.reset();
    lastIRQAt=t;irqSnapshot=handledCallbacks;rxSnapshot=rxDescriptors;txSnapshot=txDone;
    refreshingIQ=retainedIQ=false;refreshIQ={};periodicCalDeadline=0;
    calibrationDeadline=t+kInitialCalMs;nextCal=t;nextNF=t+kLongCalibrationMs;
    initial9287=waitForRX;
    if(initial9287){
        cal9287={};cal9287.stage="nf-measure";
        cal9287.started=cal9287.stepStarted=t;
        cal9287Generation=owner._resetGeneration;
        calibrationErrno=0;
        calibrationDeadline=t+AthFamily9287InitialMaxMs;
        operationDeadline=calibrationDeadline+kConnectMs;
    }
    nextANI=t+kANIIntervalMs;nextPeriodicCal=t+kPeriodicCalibrationMs;
    if(!preserve)phase=stationRequested?Ath9kConnecting:Ath9kScanning;
    // AR9160 steps through multi-sample calibration before it can probe.
    const auto directedDwell=board.macVersion==0x40?6000U:4000U;
    stageAt=t+(scanTX&&scanProbe.length?directedDwell:kDwellMs);
    if(scan&&observeScan){
        observeScan=false;
        if(scanTX||stationRequested||preserve||surveyMode!=AthSurveyRadar||!radarDetector.region||
           !Ath9kChannelIsDFS(channel)||!dfs.clear(channel,t))return "family-dfs-observation-unavailable";
        observation.start(channel,owner._resetGeneration,t);
        stageAt=t+Ath9k::DFSClient::Observation::duration;
        operationDeadline=stageAt+5000;
    }
    return nullptr;
}

inline bool Ath9kFamilyStation::serviceCoexistence(uint64_t t)
{
    if(!authorizedLink||!station.ht40Active||channel>13||leaving||csaPending||
       background.phase!=Visit::None||(security&&security->pairRekey))return true;
    if(coexistence.reportPending&&txCount<kPendingLimit){
        uint8_t action[22];
        const auto len=coexistence.report(action,sizeof(action),t);
        if(len){
            const auto header=station.header(frame,sizeof(frame),0xd0);
            memcpy(frame+header,action,len);
            if(!header||!queueFrame(frame,header+len,true))return false;
            ++coexistenceReports;
        }
    }
    if(coexistence.restricted(t)){
        if(coexistence.reportPending||txCount||txInFlight)return true;
        forceHT20=true;++coexistenceFallbacks;
        return prepareChannelSwitch(channel,t,true);
    }
    const auto interval=uint64_t(coexistence.scanIntervalSeconds)*1000;
    if(!coexistence.nextScan)coexistence.nextScan=t+interval;
    if(t>=coexistence.nextScan){
        Ath9kControlRequest scanRequest={};
        scanRequest.flags=Ath9kScanBackground;
        if(startBackground(scanRequest)==kIOReturnSuccess)++coexistenceScans;
        coexistence.nextScan=t+interval;
    }
    return true;
}

inline bool Ath9kFamilyStation::trainPAPRD(uint64_t t)
{
    if(periodicCalDeadline||nfMeasurementDeadline||nfLoadDeadline||
       !authorizedLink||!station.htActive||!calibrated||!txDone||txInFlight||txCount||
       leaving||csaPending||csaResuming||retune||scan||background.phase!=Visit::None||
       servicePeriod||psWindow||ps.exitNeeded||txControlActive||
       (security&&security->pairRekey))return true;
    if(!board.enhanced)return true;
    if(channel<=Ath9kChannels2GHz){
        AthFamilyRadioStats rf={};ath_family_radio_stats(hal,&rf);
        if((rf.mciActive&&rf.btPriority)||rf.wirePriority)return true;
    }
    const int mask=ath_family_paprd_next(hal);
    if(!mask)return true;
    if(mask<0)return dmaFault("family-paprd-start");
    // A local null frame with no ACK, never part of the Ethernet queue.
    auto &packet=queuedTX();
    packet=QueuedTX();
    packet.management=true;packet.length=1800;
    packet.bytes[0]=0x48;
    for(unsigned n=4;n<=16;n+=6)memcpy(packet.bytes+n,board.mac,6);
    auto &q=txQueues[0];
    auto &active=q.slots[q.head];
    active=ActiveTX();active.control=true;active.length=packet.length;
    auto &d=active.descriptor;
    d.noAck=true;d.paprdMask=uint8_t(mask);d.rates[0]=0x80;d.tries[0]=1;
    d.duration[0]=Ath9k::HT20::duration(0x80,1804);
    if(!publishTX(packet,0,q.head,active,t))return dmaFault("family-paprd-submit");
    recordTXChain(q,1,t);txControlActive=true;
    return true;
}

inline bool Ath9kFamilyStation::noiseFloorTimeout(uint64_t t,bool measuring)
{
    if(measuring)++nfMeasurementTimeouts;
    else ++nfLoadTimeouts;
    nfLastFailure=measuring?"measurement-timeout":"load-timeout";
    nfLastTimeoutUptimeMs=t;
    nfLastTimeoutDurationMs=t-(measuring?nfMeasurementDeadline-kNFMeasurementTimeoutMs:nfLoadStartedMs);
    if(!measuring)nfLastLoadDurationMs=nfLastTimeoutDurationMs;
    nfLastTimeoutAGC=nfLastAGC;
    nfLastTimeoutGeneration=owner._resetGeneration;
    recoverRuntime(Recovery::Calibration,measuring?"family-nf-measurement-timeout":"family-nf-load-timeout");
    return false;
}

inline bool Ath9kFamilyStation::serviceNoiseFloor(uint64_t t)
{
    switch(ath_family_nf_step(hal,&nfLastAGC)){
    case AthFamilyNFMeasurementPending:
        if(!nfMeasurementDeadline)nfMeasurementDeadline=t+kNFMeasurementTimeoutMs;
        if(t>=nfMeasurementDeadline)return noiseFloorTimeout(t,true);
        nfState="waiting-measurement";
        nextNF=t+kInitialCalPollMs;
        return true;
    case AthFamilyNFLoadPending:
        nfMeasurementDeadline=0;
        if(!nfLoadDeadline){
            nfLoadStartedMs=t;
            nfLoadDeadline=t+kNFLoadTimeoutMs;
            ++nfLoadStarts;
        }
        if(t>=nfLoadDeadline&&board.ar9485&&authorizedLink&&
           nfLoadDeadline-nfLoadStartedMs==kNFLoadTimeoutMs&&t-nfLoadStartedMs<kAR9485NFLoadTimeoutMs){
            nfLoadDeadline=nfLoadStartedMs+kAR9485NFLoadTimeoutMs;
            ++nfLoadDeferrals;
        }
        if(t>=nfLoadDeadline)return noiseFloorTimeout(t,false);
        nfState=nfLoadDeadline-nfLoadStartedMs>kNFLoadTimeoutMs?"loading-deferred":"loading";
        nextNF=t+kNFLoadPollMs;
        return true;
    case AthFamilyNFLoaded:
        nfLastLoadDurationMs=nfLoadDeadline?t-nfLoadStartedMs:0;
        if(nfLastLoadDurationMs>=kNFLoadTimeoutMs)++nfLoadLateCompletions;
        nfLoadStartedMs=0;
        nfLoadDeadline=0;nfState="completed";
        ++nfLoadCompletions;
        nextNF=t+kLongCalibrationMs;
        return true;
    case AthFamilyNFFault:
        nfLastFailure="mmio";
        fail("family-nf-mmio-unavailable",true);
        return false;
    }
    return false;
}

inline bool Ath9kFamilyStation::serviceCalibration(uint64_t t)
{
    if((!configured&&!scanTX)||leaving||background.phase==Visit::Away)return true;
    if(board.enhanced&&calibrated&&!periodicCalDeadline&&t>=nextNF&&!serviceNoiseFloor(t))return false;
    // NF still owns AGC while a measurement or load is pending.
    if(nfLoadDeadline||nfMeasurementDeadline)return true;
    if(authorizedLink){
        if(!ath_family_coexist_tick(hal,t)){fail("family-btcoex-mmio",true);return false;}
        if(!refreshingIQ&&t>=nextANI){
            if(peerSignalAt&&(t<peerSignalAt||t-peerSignalAt>station.beaconTimeoutMs())){
                peerSignalAt=0;peerRSSI=-127;
                ath_family_ani_clear_beacon(hal);++aniExpiries;
            }
            if(!ath_family_ani(hal,&ani)){fail("family-ani-mmio",true);return false;}
            ++aniSamples;
            const bool previous=radioLoad.high(t);
            if(ani.cycles&&ani.busy<=ani.cycles&&ani.receive<=ani.busy&&ani.transmit<=ani.cycles){
                surveyCycles+=ani.cycles;surveyBusy+=ani.busy;
                surveyRX+=ani.receive;surveyTX+=ani.transmit;
            }else ++surveyRejected;
            radioLoad.observe(ani.cycles,ani.busy,ani.receive,t,ani.transmit);
            const bool loaded=radioLoad.high(t);
            if(previous!=loaded)++loadTransitions;
            // Keep upstream ANI thresholds. Poll more frequently only
            // during sustained contention. NF and calibration still own AGC.
            nextANI=t+(loaded?kANIIntervalMs/2:kANIIntervalMs);
        }
        if(t>=nextPeriodicCal&&calibrated&&!periodicCalDeadline){
            if(shared9287&&!secondary&&!initial9287&&acking&&running&&armed&&
               background.phase==Visit::None&&!ps.blocksData()&&!servicePeriod&&!csaPending&&!retune&&
               !(security&&security->pairRekey)){
                refreshGeneration=owner._resetGeneration;
                refreshingIQ=true;refreshIQ={};++periodicCalRuns;
                periodicCalDeadline=t+68000;nextCal=t;
            }else if(shared9287&&!secondary){
                // Let servicePower see a due deadline while the AP still
                // expects us asleep. Wait for PM=0 ACK before measuring.
                if(!ps.blocksData()&&!servicePeriod)nextPeriodicCal=t+1000;
                return true;
            }else if(ath_family_restart_periodic_calibration(hal)){
                ++periodicCalRuns;periodicCalDeadline=t+kInitialCalMs;
                nextCal=t;
            }
            nextPeriodicCal=t+kPeriodicCalibrationMs;
        }
    }
    if(t<nextCal)return true;
    if(refreshingIQ){
        const auto previous=refreshIQ.attempts;
        const int result=refreshGeneration==owner._resetGeneration&&running&&armed&&acking?
            ath_family_9287_refresh(hal,&refreshIQ,t):-1;
        if(previous<2&&refreshIQ.attempts==2)++iqRefreshRetries;
        if(result<0||(!result&&t>=periodicCalDeadline)||(result==AthIQRetained&&retainedIQ)){
            ++iqRefreshFaults;
            if(ath_family_last_failed_register(hal))fail("family-periodic-iq-mmio",true);
            else recoverRuntime(Recovery::Calibration,"family-periodic-iq-unverified");
            return false;
        }
        if(!result){
            nextCal=t+100;
            if(ath_family_rf_killed(hal)){fail("family-rfkill");return false;}
            return true;
        }
        refreshingIQ=false;periodicCalDeadline=0;
        retainedIQ=result==AthIQRetained;
        if(retainedIQ){++iqRefreshRetained;nextPeriodicCal=t+60000;}
        else ++iqRefreshUpdated;
        nextNF=t;nextCal=t+100;
        publish();
        return true;
    }
    const bool longcal=!initial9287&&!board.enhanced&&t>=nextNF;
    if(initial9287&&(!running||!armed||(!cal9287.iqDeferred&&(txInFlight||acking))||
       (cal9287.iqDeferred&&!acking)||cal9287Generation!=owner._resetGeneration)){
        fail("family-9287-calibration-ownership",true);return false;
    }
    const auto result=initial9287?ath_family_9287_initial_step(hal,&cal9287,t):ath_family_calibrate(hal,longcal);
    if(initial9287){
        if(result<0){
            calibrationErrno=unsigned(-result);
            char detail[80];
            snprintf(detail,sizeof(detail),"family-9287-calibration-%s",cal9287.stage);
            fail(detail,true);return false;
        }
        if(result>0||cal9287.iqParked){
            initial9287=false;
            nextNF=t+kLongCalibrationMs;
        }
    }
    if(result<0){
        calibrationErrno=unsigned(-result);
        fail("family-calibration",ath_family_last_failed_register(hal)!=0);
        return false;
    }
    if(!result&&!stationReady()&&t>=calibrationDeadline){
        fail("family-initial-calibration-timeout");return false;
    }
    if(result>0)periodicCalDeadline=0;
    else if(periodicCalDeadline&&t>=periodicCalDeadline){
        recoverRuntime(Recovery::Calibration,"family-periodic-calibration-timeout");
        return false;
    }
    // A parked IQ entry is inactive, even if periodic NF reports success.
    const bool parked=shared9287&&cal9287.iqParked&&cal9287Generation==owner._resetGeneration;
    calibrated=calibrated||(result>0&&!parked);
    // Multi-sample legacy calibration can require dozens of completions.
    // Poll DONE more often on return without extending the off-channel deadline.
    const auto cadence=!board.enhanced&&background.phase==Visit::Resume?3U:kInitialCalPollMs;
    nextCal=t+(!initial9287&&stationReady()?kCalibratedPollMs:cadence);
    if(longcal)nextNF=t+kLongCalibrationMs;
    if((acking||(!scan&&stationReady()))&&ath_family_rf_killed(hal)){
        fail("family-rfkill");return false;
    }
    if(!scan&&stationReady()&&!acking&&dfs.live(now())){
        // RX can populate the BSS cache while initial IQ is still running.
        if(!stationPowerReady())return false;
        const auto aid=background.phase==Visit::Resume||csaResuming?station.aid:0;
        if(!ath_family_set_station(hal,profile.bssid,aid,true,!aid||(station.capability&0x400U))){
            fail("family-station-ack-gate");return false;
        }
        acking=true;programmedAid=aid;
        if(shared9287&&cal9287Generation==owner._resetGeneration)publish();
        if(background.phase==Visit::None&&!csaResuming)operationDeadline=t+kConnectMs;
    }
    return true;
}
