// Included once after the private station class in Ath9kPCIFamilies.cpp.

inline void Ath9kFamilyStation::securityLost(Ath9kSecuritySession &sec,uint64_t t,const char *reason)
{
    owner.setProperty("Ath9kStationLastSecurityFailure",reason);
    // A stale TX descriptor cannot carry data into the new key epoch.
    txCount=0;cancelTXAuthorization();
    sec.reset();station.lost(t,15);clearRXBlockAck();link(false);
}

inline void Ath9kFamilyStation::cancelTXAuthorization()
{
    if(txControlActive){
        auto &queue=txQueues[Ath9k::WMM::BE];
        queue.slots[queue.head].authorize=false;
    }
}

inline bool Ath9kFamilyStation::eapol(const uint8_t *bytes,size_t n,uint64_t t)
{
    auto &sec=*security;
    using S=AthSecurity::Supplicant<Ath9kKernelCrypto>;
    if(!sec.begun)return true;
    const auto result=sec.supplicant.receive(bytes,n);
    if(result==S::Ignore)return true;
    if(result==S::Fatal){
        securityLost(sec,t,sec.supplicant.error);return true;
    }
    sec.deadline=t+15000;
    if(sec.supplicant.pairwisePending()){
        sec.pairRekey=true;txCount=0;
        cancelTXAuthorization();
        if(rxBATIDs)reorder.dropPending();
        link(false);
    }
    if(result==S::Keys||result==S::PairKeys||result==S::GroupKeys){
        txCount=0;
        if(!sec.installNativeKeys(result==S::GroupKeys,station.config.allowTKIPGroup)){
            securityLost(sec,t,"family-tkip-gtk-reuse");return true;
        }
        fragments.reset();sec.pairRekey=false;
        if(result!=S::GroupKeys){
            if(rxBATIDs)reorder.dropPending();
            cancelTXAuthorization();sec.waitingM4ACK=true;sec.authorized=false;link(false);
        }
    }
    const auto nFrame=station.encapsulate(sec.supplicant.output,sec.supplicant.outputLength,frame,sizeof(frame));
    const bool m4=sec.waitingM4ACK&&sec.supplicant.outputLength>=21&&
                  AthSecurity::be16(sec.supplicant.output+19)==0x030a;
    // Control frames drain data already owned by hardware before
    // publishing frames from the new association/key epoch.
    return queueFrame(frame,nFrame,false,m4,true);
}

inline void Ath9kFamilyStation::reportTKIPMICFailure(Ath9kSecuritySession &sec,uint64_t t)
{
    ++tkipMICFailures;
    const bool repeated=lastTKIPMICFailure&&t>=lastTKIPMICFailure&&t-lastTKIPMICFailure<kTKIPWindowMs;
    lastTKIPMICFailure=t;
    if(repeated){
        tkipBlockedUntil=t+kTKIPWindowMs;
        txCount=0;
    }
    const auto packet=sec.supplicant.groupMICFailure(ethernet,sizeof(ethernet));
    const auto wired=packet?station.encapsulate(ethernet,packet,frame,sizeof(frame)):0;
    const auto length=wired?Ath9k::CCMP::encrypt(sec.ccmp,frame,wired,sec.transmitFrame,sizeof(sec.transmitFrame)):0;
    if(length)(void)queueFrame(sec.transmitFrame,length,false,false,true);
    if(repeated){
        owner.setProperty("Ath9kStationLastSecurityFailure","family-tkip-countermeasures");
        disconnect(kMichaelMICFailure,true);
    }
}

// False means that TX must stay inhibited. The caller must leave the
// current service pass. Retuning and retiring DMA only happen on the timer.
inline bool Ath9kFamilyStation::stationPowerReady()
{
    if(!running||retune)return false;
    if(!configured||!stationPower||stationPowerGeneration!=owner._resetGeneration||
       channel!=station.config.channel||channel!=profile.channel||
       !Station::equal(station.config.bssid,profile.bssid,6)){
        fail("family-power-stale-tune");return false;
    }
    if(dfs.home)return true; // DFS has its own live-beacon and vacate gates.
    const auto t=now();
    const auto primary=cache.cappedPower(profile.bssid,channel,country,t,stationPower,0,&powerSources);
    if(!primary){fail("family-bss-power-prohibited");return false;}
    const auto wide=secondary?cache.cappedPower(profile.bssid,channel,country,t,primary,secondary):primary;
    if(wide==stationPower)return true;
    // A missing or forbidden extension still allows a verified HT20 primary.
    if(!wide&&!forceHT20){forceHT20=true;++regulatoryNarrowings;}
    const unsigned reduced=wide?wide:primary;
    if(reduced<profile.powerLimitTwiceDb){
        profile.powerLimitTwiceDb=reduced;
        if(reduced<stationPower)++powerReductions;
    }
    if(authorizedLink||csaResuming){
        // A power change cannot replace or advance an announced channel switch.
        if(!prepareChannelSwitch(csaPending?csaChannel:channel,csaPending?csaDeadline:t,true)){
            fail("family-power-quiet",true);return false;
        }
        (void)delay(1);
        return false;
    }
    if(leaving||station.config.externalMLME){
        fail("family-power-reauth-required");return false;
    }
    if(joinPowerRetried){fail("family-power-retry-exhausted");return false;}
    if(!ath_family_tx_quiet(hal)){fail("family-power-quiet",true);return false;}
    // Keep the request, never the in-progress exchange. tune(...,false)
    // stops DMA and clears queued frames, association state and session keys.
    joinPowerRetried=true;++joinPowerRetries;
    acking=false;csaQuiet=true;
    retune=true;phase=Ath9kPreparing;operationDeadline=t+kConnectMs;
    (void)delay(1);
    return false;
}

inline bool Ath9kFamilyStation::prepareChannelSwitch(uint8_t target,uint64_t due,bool quiet,uint8_t targetPower)
{
    if(!csaPending||csaChannel!=target){csaDeadline=due;csaPower=targetPower;}
    else{
        if(due<csaDeadline)csaDeadline=due;
        if(targetPower<csaPower)csaPower=targetPower;
    }
    csaPending=true;csaChannel=target;
    if(quiet&&!csaQuiet){
        if(!ath_family_tx_quiet(hal))return false;
        csaQuiet=true;acking=false;
    }
    return true;
}

inline bool Ath9kFamilyStation::announceSwitch(uint8_t target,uint8_t count,bool quiet,uint8_t cap,uint64_t t)
{
    const auto due=t+Discovery::switchDelayMs(count,station.beaconIntervalTU);
    if(!prepareChannelSwitch(target,due,quiet,cap))return false;
    csaAnnounced=true;
    // Interrupt-driven RX may have a much later watchdog already armed.
    if(csaDeadline<=t+40&&(!timerDueUs||timerDueUs>workClockUs()+1000U))
        return delay(1);
    return true;
}

inline bool Ath9kFamilyStation::cancelSwitch(uint64_t t)
{
    if(!csaPending||!csaAnnounced)return true;
    ++csaCancelled;
    csaPending=csaAnnounced=false;csaChannel=0;csaPower=255;csaDeadline=0;
    // A quiet announcement already aborted TX DMA. Retire the old descriptors
    // via a verified stop on the timer before allowing TX on the same channel.
    if(csaQuiet)return prepareChannelSwitch(channel,t,true)&&delay(1);
    return true;
}

inline bool Ath9kFamilyStation::switchAction(const uint8_t *p,size_t n,uint64_t t,bool verified)
{
    if(!configured||!authorizedLink||!stationReady()||csaPending||csaResuming||dfs.home||
       scan||retune||leaving||background.phase!=Visit::None||station.phase!=Station::Phase::Associated||
       n<26||!Station::equal(p+10,station.config.bssid,6)||!Station::equal(p+16,station.config.bssid,6)||
       (!Station::equal(p+4,board.mac,6)&&!(p[4]==255&&p[5]==255&&p[6]==255&&p[7]==255&&p[8]==255&&p[9]==255))||
       (!verified&&((p[1]&0x40U)||p[24]==9)))return false;
    Discovery::SwitchAction action;
    if(!action.parse(p,n))return false;
    if(action.publicOnly){
        // Public actions may request silence but cannot select the new channel.
        if(action.quiet&&!announceSwitch(channel,2,true,255,t))fail("family-csa-public-quiet",true);
        return true;
    }
    if(action.target==channel&&!action.quiet)return true;
    if(!announceSwitch(action.target,action.count,action.quiet,255,t))fail("family-csa-action",true);
    else ++actionSwitches;
    return true;
}

inline void Ath9kFamilyStation::followChannelSwitch(uint64_t t)
{
    const bool moving=channel!=csaChannel;
    csaAnnounced=false;
    const auto requested=csaPower<profile.powerLimitTwiceDb?unsigned(csaPower):profile.powerLimitTwiceDb;
    const auto limit=cache.cappedPower(profile.bssid,csaChannel,country,t,requested);
    if(!limit||permission(country,{csaChannel,0},limit).result!=Regulatory::Result::Ready){
        fail("family-channel-switch-not-permitted");
        return;
    }
    profile.powerLimitTwiceDb=limit;
    // The CSA primary does not authorize reuse of the source extension.
    if(moving&&secondary)forceHT20=true;
    // A pure power update can keep the active secondary only after a new
    // regulatory decision. Never widen here or inherit it at a new primary.
    if(!moving&&secondary&&!forceHT20){
        const auto wide=cache.cappedPower(profile.bssid,channel,country,t,limit,secondary);
        if(!wide||!station.ht40Active||!supportsHT40(channel)||
           permission(country,{channel,secondary},wide).result!=Regulatory::Result::Ready||
           (channel<=13&&coexistence.restricted(t)))forceHT20=true;
        else profile.powerLimitTwiceDb=wide;
    }
    const bool sameBand=(channel>Ath9kChannels2GHz)==(csaChannel>Ath9kChannels2GHz);
    const bool preserve=sameBand&&(authorizedLink||csaResuming)&&station.phase==Station::Phase::Associated&&calibrated&&
        background.phase==Visit::None&&!leaving&&!txControlActive&&
        (!security||(security->authorized&&!security->pairRekey));
    if(preserve){
        const auto target=csaChannel;
        if(!csaResuming)resumeMoves=0;
        if(moving)++resumeMoves;
        csaPending=csaQuiet=false;csaMoved=resumeMoves!=0;
        csaResuming=true;csaBeaconSeen=false;csaResumeDeadline=t+kCSAResumeMs;
        beginRoamHold(t);link(false);
        // The HT40 extension on the source channel is specific to that
        // channel. Start on the new primary and retain the key epoch.
        profile.channel=target;station.config.channel=target;
        station.lastProtectedRX=0;
        if(moving||forceHT20){
            station.config.secondary=0;station.ht40Active=false;
            station.htPeer.secondary=0;station.htPeer.operationWide=false;
        }
        phase=Ath9kPreparing;operationDeadline=0;
        if(const auto *reason=tune(target,true,true)){fail(reason,true);return;}
        if(moving)++csaCount;else ++localRetunes;
        (void)delay(1);
        return;
    }
    if(external&&external->active){
        externalClose(4,"external-channel-switch-reauth-required");
        finishIdle();
        return;
    }
    const Ath9k::ChannelSpec spec{csaChannel,forceHT20?int8_t(0):requestedSecondary(profile.flags)};
    if(!supportsHT40(csaChannel)||permission(country,spec,profile.powerLimitTwiceDb).result!=Regulatory::Result::Ready)
        forceHT20=true;
    profile.channel=csaChannel;
    if(moving)++csaCount;else ++localRetunes;
    retune=true;phase=Ath9kPreparing;operationDeadline=t+kConnectMs;
    link(false);
}

inline bool Ath9kFamilyStation::reviewRoam(uint64_t t)
{
    if(!(profile.flags&Ath9kAutoReconnect)||t<nextRoamAt||station.config.externalMLME)return false;
    const bool lost=station.phase==Station::Phase::Backoff;
    if(!lost){
        if(periodicCalDeadline||!proactiveRoam||!authorizedLink||station.phase!=Station::Phase::Associated||
           dfs.home||retune||leaving||scan||csaPending||csaResuming||t<nextRoamReview||
           background.phase!=Visit::None||ps.blocksData()||servicePeriod||
           (security&&(!security->authorized||security->pairRekey)))return false;
        nextRoamReview=t+250;
    }
    const auto *best=cache.best(profile,txMask,t,true,country);
    if(!lost&&(!roamGuard.ready(best,peerRSSI,t)||txCount||txInFlight))return false;
    if(!best||!Station::unicast(best->bssid))return false;
    // A different BSSID gets its own cap, bounded by the original request.
    const auto capped=cache.cappedPower(best->bssid,uint8_t(best->channel),country,t,requestedStationPower);
    if(!capped||permission(country,{uint8_t(best->channel),0},capped).result!=Regulatory::Result::Ready)
        return false;
    waitingForAP=apReacquiring=false;
    if(!lost)++proactiveRoams;
    const auto requested=requestedSecondary(profile.flags);
    const auto extension=requested>0?16U:32U;
    const Ath9k::ChannelSpec spec{uint8_t(best->channel),requested};
    forceHT20=requested&&(!supportsHT40(best->channel)||!(best->flags&extension)||
        permission(country,spec,capped).result!=Regulatory::Result::Ready);
    profile.powerLimitTwiceDb=capped;powerSources=0;
    joinPowerRetried=false;
    memcpy(profile.bssid,best->bssid,6);
    profile.channel=best->channel;
    beginRoamHold(t);
    nextRoamAt=t+(lost?15000:30000);
    ++roamCount;
    retune=true;phase=Ath9kPreparing;operationDeadline=t+kConnectMs;
    link(false);
    (void)delay(1);
    return true;
}

inline bool Ath9kFamilyStation::hardwareTXRequested()const
{
    return (profile.flags&Ath9kHardwareCCMP)||
        (boardHardwareTX&&profile.security==Ath9kWPA2PSK&&!(external&&external->active));
}

inline bool Ath9kFamilyStation::hardwareTXReady()const
{
    return hwKeyInstalled&&security&&security->ccmp.pairwise.installed&&
        AthSecurity::equal(hwKey,security->ccmp.pairwise.bytes,sizeof(hwKey));
}

inline void Ath9kFamilyStation::forgetHardwareKeyState()
{
    hwKeyInstalled=hwKeyFallback=false;hwRXMask=0;
    AthSecurity::wipe(hwKey,sizeof(hwKey));AthSecurity::wipe(hwRXKeys,sizeof(hwRXKeys));
}

inline const Ath9k::CCMP::Key &Ath9kFamilyStation::rxKey(unsigned index)const
{
    return index==4?security->ccmp.pairwise:security->ccmp.group[index];
}

inline bool Ath9kFamilyStation::matchingHardwareRXKey(const Ath9k::RXReorder::CryptoTag &tag)const
{
    return security&&tag.epoch==hwRXEpoch&&tag.index<=4&&(hwRXMask&(1U<<tag.index))&&
        rxKey(tag.index).installed&&AthSecurity::equal(rxKey(tag.index).bytes,hwRXKeys[tag.index],16);
}

inline bool Ath9kFamilyStation::hardwareRXRequested()const
{
    if(dfs.home)return false; // RX key changes stop the radar monitor.
    return board.ccmpRX&&security&&
        (station.config.externalMLME?external&&(external->flags&Ath9kAdvRXCCMP):boardHardwareRX);
}

inline bool Ath9kFamilyStation::updateHardwareRX(bool authorized)
{
    if(!running||txInFlight||nfLoadDeadline||nfMeasurementDeadline)return true;
    const uint8_t *keys[5]={};
    uint8_t mask=0;
    bool changed=false;
    for(unsigned i=0;i<5;++i){
        if(authorized&&rxKey(i).installed){keys[i]=rxKey(i).bytes;mask|=uint8_t(1U<<i);}
        if(keys[i]&&(hwRXMask&(1U<<i))&&!AthSecurity::equal(keys[i],hwRXKeys[i],16))changed=true;
    }
    if(mask==hwRXMask&&!changed)return true;
    if(!ath_family_tx_idle(hal))return true;
    if(dyn.active){
        if(!ath_family_dynack(hal,0,nullptr,nullptr))return dmaFault("family-dynack-key-reset");
        dyn.reset();
    }
    disableIRQ();
    if(!ath_family_pause_rx_keys(hal)||!busMaster(false))return dmaFault("family-ccmp-rx-stop-unverified");
    // No old descriptor may survive with a new interpretation of its
    // key index. Keep the TX status ring and discard only the RX FIFOs.
    reorder.dropPending();fragments.reset();rxContinuationPending=false;
    if(board.enhanced){
        memset(snapshot,0,board.rxStatusBytes);
        for(unsigned i=0;i<unsigned(board.rxHigh)+board.rxLow;++i){
            if(dma->writeBytes(kRXBuffers+i*kBufferBytes,snapshot,board.rxStatusBytes)!=board.rxStatusBytes)
                return dmaFault("family-ccmp-rx-descriptor-clear");
        }
        rxHigh.reset(0,board.rxHigh);rxLow.reset(board.rxHigh,board.rxLow);
    }else{
        // Legacy status is stored in the descriptor, not in the payload.
        // Rebuild the entire terminated list including the held tail before
        // changing the key epoch. RXDP will be reloaded by armReceive.
        for(unsigned i=0;i<kLegacyRXSlots;++i){
            if(!ath_family_rx_descriptor(snapshot,i+1<kLegacyRXSlots?descAddress[i+1]:0,rxAddress[i]))return dmaFault("family-rx-key-address");
            if(dma->writeBytes(i*kDescriptorBytes,snapshot,sizeof(snapshot))!=sizeof(snapshot))
                return dmaFault("family-ccmp-legacy-descriptor-clear");
        }
        hold=kNoSlot;tail=kLegacyRXSlots-1;
        rxLow.reset(0,kLegacyRXSlots);rxHigh.reset(0,0);
    }
    OSSynchronizeIO();
    if(!ath_family_ccmp_rx(hal,keys,station.config.bssid,hardwareTXRequested())){
        ++hwKeyFailures;
        return dmaFault("family-ccmp-rx-key-program");
    }
    forgetHardwareKeyState();
    ++hwRXEpoch;hwRXMask=mask;++hwRXTransactions;
    if(mask)++hwKeyInstalls;
    for(unsigned i=0;i<5;++i)if(keys[i])memcpy(hwRXKeys[i],keys[i],16);
    hwKeyInstalled=hardwareTXRequested()&&keys[4];
    if(hwKeyInstalled)memcpy(hwKey,keys[4],16);
    if(!armReceive(false)||!ath_family_set_station(hal,station.config.bssid,station.aid,
            acking,(station.capability&0x400U)!=0)||!startDeliveryIRQ())
        return dmaFault("family-ccmp-rx-restart");
    return true;
}

inline bool Ath9kFamilyStation::updateHardwareTX(bool authorized)
{
    if(!hardwareTXRequested()||!security||txInFlight)return true;
    // Do not replace key RAM while descriptors may still hold frames
    // protected with the old key. The M4 completion precedes this gate.
    if(!authorized||!security->ccmp.pairwise.installed||hardwareTXReady()||hwKeyFallback)return true;
    const auto *key=security->ccmp.pairwise.bytes;
    if(!ath_family_ccmp_tx(hal,key,station.config.bssid)){
        ++hwKeyFailures;
        hwKeyInstalled=false;hwKeyFallback=true;AthSecurity::wipe(hwKey,sizeof(hwKey));
        return ath_family_ccmp_tx(hal,nullptr,nullptr);
    }
    memcpy(hwKey,key,sizeof(hwKey));hwKeyInstalled=true;++hwKeyInstalls;
    return true;
}

inline bool Ath9kFamilyStation::service()
{
    if(servicing||!running)return true;
    servicing=true;
    struct Guard {
        Ath9kFamilyStation &s;
        ~Guard(){s.servicing=false;if(s.trimPending)s.trimWindows(0,true);}
    } guard{*this};
    dmaServiceFailure=nullptr;legacyReadShort=false;
    const auto t=now();
    if(stopDFS(t))return true;
    rxDeliveryFailed=false;
    if(!csaQuiet&&!harvest(t))return false;
    // A countdown in quiet mode can still be shortened by a newer
    // announcement. Keep receiving beacons without harvesting or refilling TX.
    if(!running||retune||(csaQuiet&&!csaPending))return true;
    const bool edmaData=board.enhanced&&authorizedLink;
    if(authorizedLink)measureIdleTXBacklog(txCount&&!txInFlight);
    const auto rxBudget=board.enhanced&&authorizedLink?kEDMARXServiceBudget:kRXServiceBudget;
    const auto rxStarted=authorizedLink?workClockUs():0;
    const auto reorderedBefore=reorder.released;
    const auto highDeadline=edmaData?rxStarted+kEDMARXHighServiceUs:0;
    const auto rxDeadline=authorizedLink?rxStarted+kEDMARXServiceUs:0;
    rxContinuationPending=false;
    if(!drain(rxHigh,true,kRXServiceBudget,highDeadline))return dmaFault(dmaServiceFailure?dmaServiceFailure:"family-rx-drain");
    if(!running||stopDFS(now())||retune||(csaQuiet&&!csaPending))return true;
    if(edmaData&&authorizedLink&&!ps.blocksData()&&txCount&&!leaving&&!csaPending&&
       !backgroundBlocksData()&&station.phase==Station::Phase::Associated&&
       (!security||(security->authorized&&!security->pairRekey))&&
       (!station.config.externalMLME||externalReadyForData())){
        const auto before=txInFlight;
        if(!submit(t,true))return false;
        if(txInFlight>before)++txEarlyRefills;
    }
    if(!drain(rxLow,false,rxBudget,rxDeadline))return dmaFault(dmaServiceFailure?dmaServiceFailure:"family-rx-drain");
    if(!running||stopDFS(now())||csaQuiet||retune)return true;
    if(!serviceRXBlockAck(t,rxDeadline))return false;
    // On a busy legacy queue close the gap between a completed chain and
    // the next one before the BSD flush. Keep all control transitions serialized.
    if(!board.enhanced&&authorizedLink&&configured&&acking&&!txInFlight&&txCount>=2&&
       !ps.blocksData()&&!leaving&&!scan&&!retune&&!csaPending&&!csaQuiet&&!csaResuming&&
       background.phase==Visit::None&&!dfs.home&&!station.config.externalMLME&&
       station.phase==Station::Phase::Associated&&t>=station.lastBeacon&&t-station.lastBeacon<500&&
       (!security||(security->authorized&&!security->pairRekey))){
        const auto tid=aggregateTID(queuedTX());
        if(tid<8&&retryBlockAckReady(tid)&&!tx9287NoAMPDU&&aggregateTID(queuedTX(1))==tid){
            if(!submit(t,true))return false;
            if(txInFlight){++txEarlyRefills;++txLegacyRefills;}
        }
    }
    if(rxDeadline){
        const auto elapsed=workClockUs()-rxStarted;
        const auto released=unsigned(reorder.released-reorderedBefore);
        ++rxServicePasses;rxServiceTotalUs+=elapsed;
        if(elapsed>rxServiceMaxUs)rxServiceMaxUs=elapsed;
        if(released>rxReorderReleasePeak)rxReorderReleasePeak=released;
    }
    auto &sink=owner._networkSink;
    if(sink.flush)sink.flush(sink.context);
    if(!running||csaQuiet||retune)return true;
    if(scan){
        if(!scanTX||t>=stageAt||ath_family_rf_killed(hal))return true;
        const bool ready=calibrated&&!txInFlight&&!txCount;
        const auto length=scanProbe.probe(frame,sizeof(frame),board.mac,channel,t,ready);
        return !length||(queueFrame(frame,length,true)&&submit(t));
    }
    if(!configured)return true;
    if(leaving)return submit(t);
    if(!stationReady()||!acking)return true;
    const bool resumeCSA=csaResuming;
    if(resumeCSA){
        if(!csaBeaconSeen)return true;
        csaResuming=false;csaResumeDeadline=0;
        station.lastBeacon=t;
    }
    if(!serviceExternal(t))return false;
    if(!running)return true;
    if(backgroundBlocksData())return submit(t);
    const bool silentAP=authorizedLink&&station.peerTimedOut(t)&&
        (profile.flags&Ath9kAutoReconnect)&&!station.config.externalMLME&&!dfs.home&&
        !csaPending&&!csaResuming&&!leaving&&!retune&&!periodicCalDeadline&&
        (!security||!security->pairRekey);
    station.tick(t);
    if(station.config.externalMLME&&station.phase==Station::Phase::Backoff){
        externalClose(station.reason,"external-peer-loss");
        finishIdle();
        return true;
    }
    if(reviewRoam(t))return true;
    if(secondary&&station.phase==Station::Phase::Associated&&!station.ht40Active){
        if(external&&external->active){
            externalClose(4,"external-peer-ht20-only");
            finishIdle();
            return true;
        }
        forceHT20=true;retune=true;
        operationDeadline=t+kConnectMs;
        phase=Ath9kPreparing;link(false);
        return delay(1);
    }
    if(station.phase==Station::Phase::Backoff || station.phase==Station::Phase::Searching){
        txCount=0;
        cancelTXAuthorization();
        clearRXBlockAck();
        if(security&&security->begun)security->reset();
        link(false);
    }
    if(security&&!security->external&&!security->begun&&station.phase==Station::Phase::Authenticating){
        uint8_t nonce[32];
        const bool seeded=Ath9kKernelCrypto::random(nonce,sizeof(nonce))&&
            security->supplicant.begin(security->pmk,nonce,board.mac,profile.bssid,station.rsn,station.rsnLength,
                station.config.allowTKIPGroup);
        AthSecurity::wipe(nonce,sizeof(nonce));
        if(!seeded)return false;
        security->begun=true;security->deadline=t+15000;
    }
    if(security&&security->begun&&(!security->authorized||security->pairRekey)&&t>=security->deadline){
        if(security->authorized){
            security->supplicant.cancelPairwiseAttempt();
            security->pairRekey=false;
        }else{
            security->reset();station.lost(t,15);link(false);
        }
        txCount=0;
        cancelTXAuthorization();
    }
    if(programmedAid!=station.aid){
        if(!ath_family_set_station(hal,profile.bssid,station.aid,true,(station.capability&0x400U)!=0))return false;
        programmedAid=station.aid;
    }
    if(txCount<kPendingLimit){
        const auto n=station.nextManagement(frame,sizeof(frame),t);
        if(n&&!queueFrame(frame,n,true))return false;
    }
    const bool up=owner._networkEnabled&&station.phase==Station::Phase::Associated&&
                  (station.config.externalMLME?externalReadyForData():
                   !security||(security->authorized&&!security->pairRekey));
    if(hardwareRXRequested()){
        if(!updateHardwareRX(up))return false;
    }else if(!updateHardwareTX(up))return false;
    if(up&&phase!=Ath9kConnected){
        if(apReacquiring)++apReturns;
        waitingForAP=apReacquiring=false;phase=Ath9kConnected;operationDeadline=0;
    }else if(!up&&phase==Ath9kConnected){
        // Extend only passive reacquisition of the same previously authorized AP.
        // No further resets and no extension for the initial handshake.
        waitingForAP=apReacquiring=silentAP;
        if(waitingForAP)++apWaits;
        phase=Ath9kConnecting;operationDeadline=t+(waitingForAP?120000U:kConnectMs);
    }else if(waitingForAP&&station.phase!=Station::Phase::Searching&&
             station.phase!=Station::Phase::Backoff){
        waitingForAP=false;operationDeadline=t+kConnectMs;
    }
    link(up,resumeCSA);
    if(dynRequested){
        const bool eligible=up&&station.htActive&&!dfs.home&&!ps.enabled&&!csaPending&&
            background.phase==Visit::None&&!leaving&&programmedAid&&!periodicCalDeadline;
        if(eligible&&dyn.active&&txInFlight&&dyn.silent(t))++dynDeferrals;
        if(!eligible&&dyn.active){
            if(!ath_family_dynack(hal,0,nullptr,nullptr))return dmaFault("family-dynack-stop");
            dyn.reset();
        }else if(eligible&&t>=dynRetryAt&&!txInFlight&&ath_family_tx_idle(hal)){
            if(!dyn.active){
                unsigned floor=0,limit=0;
                if(!ath_family_dynack(hal,0,&floor,&limit)||!dyn.start(floor,limit,t))
                    return dmaFault("family-dynack-enable");
            }else if(dyn.silent(t)){
                // Sparse traffic or aggregate-only operation cannot train
                // ACK timing. Restore the board values, then allow a retry.
                if(!ath_family_dynack(hal,0,nullptr,nullptr))return dmaFault("family-dynack-restore");
                dyn.reset();dynRetryAt=t+10000;++dynIdleRestores;
            }else if(const unsigned desired=dyn.wanted(t)){
                if(!ath_family_dynack(hal,desired,nullptr,nullptr))return dmaFault("family-dynack-update");
                dyn.applied(desired,t);
            }
        }
    }
    if(resumeCSA&&up){
        for(unsigned tid=0;tid<8;++tid)
            if(csaResetTXBA&(1U<<tid))endTXBlockAck(tid,t);
        csaResetTXBA=0;
        // A chain can change frequency twice before the first usable beacon.
        // Commit the number of hops only when the same session is live again.
        if(csaMoved){csaPreserved+=resumeMoves;++preservedSequences;}
        resumeMoves=0;
        if(csaMoved&&external&&external->active)
            externalEvent(Ath9kEventChannelChanged,nullptr,0,0,station.htActive?1U:0U);
        publish();
    }
    if(authorizedLink&&reconnecting!=Recovery::None){
        if(reconnecting==Recovery::Health){
            ++healthRecoveries;
            owner.setProperty("Ath9kRecoveryState","family-health-recovered");
        }else if(reconnecting==Recovery::IRQ){
            ++irqRecoveries;
            owner.setProperty("Ath9kRecoveryState","family-irq-recovered");
        }else if(reconnecting==Recovery::TX){
            ++txRecoveries;
            if(shared9287||adaptiveLegacy)txRecoveredGeneration=owner._resetGeneration;
            owner.setProperty("Ath9kRecoveryState","family-tx-recovered");
        }else if(reconnecting==Recovery::DMA){
            ++dmaRecoveries;
            owner.setProperty("Ath9kRecoveryState","family-dma-recovered");
        }else if(reconnecting==Recovery::Calibration){
            ++calibrationRecoveries;
            calibrationLastRecoveryDurationMs=now()-calibrationRecoveryStartedMs;
            owner.setProperty("Ath9kRecoveryState","family-calibration-recovered");
        }else owner.setProperty("Ath9kRecoveryState","family-background-recovered");
        reconnecting=Recovery::None;
        publish();
    }
    if(!serviceCoexistence(t))return false;
    if(!csaQuiet&&!servicePower(t))return false;
    if(psWindow)return true;
    if(!dfs.home&&!csaQuiet&&!ps.blocksData()&&!trainPAPRD(t))return false;
    if(csaQuiet)return true;
    if(up&&sink.writable&&txCount<kPendingLimit-2)sink.writable(sink.context);
    return !running||submit(t);
}

inline void Ath9kFamilyStation::finishIdle(bool keepProfile)
{
    roamHolding=false;
    externalScanDone(Ath9kScanCancelled);
    externalClose(kDataReason,"family-idle");
    if(!stopDMA()){fail("family-dma-stop-unverified");return;}
    if(scan)++scanSerial;
    cancelTimer();
    if(leaving&&txLeaving)owner.setProperty("Ath9kDisconnectTXStatus","deadline");
    clearSoftware();
    if(!keepProfile){AthSecurity::wipe(&profile,sizeof(profile));forceHT20=false;}
    scan=retune=false;reconnecting=Recovery::None;phase=Ath9kIdle;operationDeadline=0;error[0]=0;failureRegister=0;
    owner.setProperty("Ath9kRecoveryState","family-idle");
    publish();
}

inline void Ath9kFamilyStation::resumeProfile()
{
    if(phase!=Ath9kIdle||!profile.ssidLength||!owner._networkEnabled)return;
    phase=Ath9kPreparing;retune=true;operationDeadline=now()+kConnectMs;
    (void)delay(1);
}

inline void Ath9kFamilyStation::disconnect(uint16_t reason,bool keepMICReport)
{
    resumePending=false;
    if(leaving)return;
    if(!running||!authorizedLink||!stationReady()||!acking||!station.aid){
        owner.setProperty("Ath9kDisconnectTXStatus","local-only");finishIdle();return;
    }
    if(!keepMICReport)txCount=0;
    const auto n=station.header(frame,sizeof(frame),0xc0);
    Station::put16(frame+n,reason);
    const bool pmf=security&&security->pmf.negotiated&&security->ccmp.pairwise.installed;
    const auto protectedLength=pmf?Ath9k::PMF::encrypt(security->ccmp,frame,n+2,
        security->transmitFrame,sizeof(security->transmitFrame)):0;
    if((pmf&&!protectedLength)||!queueFrame(pmf?security->transmitFrame:frame,
        pmf?protectedLength:n+2,true,false,false,true)){finishIdle();return;}
    leaving=txLeaving=true;leaveDeadline=now()+250;link(false);
    if(security)security->forget();
    AthSecurity::wipe(&profile,sizeof(profile));
    owner.setProperty("Ath9kDisconnectReason",reason,16);
    owner.setProperty("Ath9kDisconnectTXProtected",pmf);
    owner.setProperty("Ath9kDisconnectTXStatus","queued");
    (void)delay(1);
}
