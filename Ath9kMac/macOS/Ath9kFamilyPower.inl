// Included once after the private station class in Ath9kPCIFamilies.cpp.

inline bool Ath9kFamilyStation::wakeForService()
{
    if(!psWindow)return true;
    if(!ath_family_power_window(hal,false))return false;
    const auto end=now();
    if(end>=napStarted){napTotal+=end-napStarted;++napCount;}
    napStarted=0;psWindow=false;++ps.wakes;
    return true;
}

inline bool Ath9kFamilyStation::servicePower(uint64_t t)
{
    if(!ps.enabled||!authorizedLink)return true;
    if((ps.phase==FamilyPS::Phase::Entering||ps.phase==FamilyPS::Phase::Exiting)&&
       ps.deadline&&t>=ps.deadline)return dmaFault("family-pm-notice-timeout");
    if(ps.phase==FamilyPS::Phase::Failed)return dmaFault("family-pm-transition");
    if(servicePeriod&&t>=eospDeadline){
        ++uapsdTimeouts;servicePeriod=false;ps.exitNeeded=true;
        triggerFailed(t);
    }
    if(txInFlight)return true;
    // A permanently idle station still needs its scheduled IQ refresh.
    // Finish an outstanding service period before issuing PM=0.
    const bool iqDue=shared9287&&!secondary&&calibrated&&nextPeriodicCal&&
        t>=nextPeriodicCal&&!servicePeriod;
    const bool busy=iqDue||txCount||leaving||csaPending||csaResuming||retune||scan||
        (security&&security->pairRekey)||rxHigh.continuationBytes||rxLow.continuationBytes||background.phase!=Visit::None||
        nfMeasurementDeadline||nfLoadDeadline||periodicCalDeadline||rxContinuationPending;
    const auto &beacon=ps.beacon;
    const uint64_t interval=(uint64_t(beacon.intervalTU)*1024U)/1000U;
    const bool fresh=beacon.valid&&beacon.generation==owner._resetGeneration&&
        beacon.aid==station.aid&&t>=beacon.seenMs&&t-beacon.seenMs<interval;
    if(!fresh&&ps.phase==FamilyPS::Phase::Dozing)ps.exitNeeded=true;
    if(uapsdPolicy.resume(t,fresh&&!busy&&ps.phase==FamilyPS::Phase::Awake&&
       !ps.exitNeeded&&!beacon.unicast&&!beacon.multicast&&station.uapsdRequested&&
       station.htPeer.uapsd&&station.qosActive()&&t>=psRetryAt&&
       t>=ps.lastActivity&&t-ps.lastActivity>=200)){
        psLosses=0;nextTrigger=t;psRetryAt=0;++uapsdRestarts;
    }
    const auto kind=ps.wanted(t,busy,fresh&&!ps.exitNeeded&&!uapsdPolicy.suspended&&t>=psRetryAt);
    if(kind!=FamilyPS::Null::None){
        const bool enter=kind==FamilyPS::Null::Enter;
        if(txCount>=kPendingLimit)return dmaFault("family-pm-notice-queue");
        const auto length=station.header(frame,sizeof(frame),enter?0x1148:0x0148);
        if(!length||!queueFrame(frame,length,true))return false;
        // A PM=0 notice must precede queued traffic, including rekey.
        auto index=queuedIndex(txCount-1);
        for(unsigned i=txCount-1;i;--i)queuedIndex(i)=queuedIndex(i-1);
        queuedIndex(0)=index;
        queuedTX().powerNotice=enter?3:4;
        ps.queued(kind,t);servicePeriod=false;
        return true;
    }
    if(ps.phase!=FamilyPS::Phase::Dozing||busy||!fresh||servicePeriod)return true;
    const bool triggerEnabled=station.uapsdRequested&&station.qosActive()&&station.htPeer.uapsd;
    if(triggerEnabled&&uapsdPolicy.suspended){ps.exitNeeded=true;return true;}
    if(triggerEnabled&&t>=nextTrigger){
        const auto n=station.header(frame,sizeof(frame),0x11c8);
        if(n!=24)return false;
        // All four U-APSD ACs were requested. Avoid a trigger on an
        // admission-controlled AC, and keep the initial trigger on BE.
        constexpr uint8_t order[4]={0,6,5,1};
        uint8_t trigger=16;
        for(unsigned i=0;i<4;++i){
            const uint8_t tid=order[(uapsdTriggers+i)%4];
            if(!station.htPeer.ac[Ath9k::WMM::category(tid)].admission){trigger=tid;break;}
        }
        if(trigger==16){ps.exitNeeded=true;triggerFailed(t);return true;}
        frame[24]=trigger;frame[25]=0;
        if(!queueFrame(frame,26,true))return false;
        queuedTX().powerNotice=5;uapsdData=false;servicePeriod=true;eospDeadline=t+40;
        nextTrigger=t+100;++uapsdTriggers;
        return true;
    }
    // Keep TIM and DTIM reception on the home channel. Bound a nap
    // even if an AP stops sending beacons. Never sleep across a poll.
    const uint64_t remaining=interval-(t-beacon.seenMs);
    const auto ms=FamilyPS::idleWindow(t,remaining,nextTrigger,triggerEnabled,psLosses);
    if(ms&&!timerDueUs&&!irqEnabled&&ath_family_tx_idle(hal)){
        if(!delay(ms)||!ath_family_power_window(hal,true))return false;
        napStarted=now();psWindow=true;++ps.dozes;
    }
    return true;
}

inline void Ath9kFamilyStation::power(bool on)
{
    if(!on){
        ++suspendCount;
        resumePending=false;
        owner.setProperty("Ath9kFamilyWoWReason",UInt64(0),32);
        owner.setProperty("Ath9kFamilyWoWReasonValid",false);
        roamHolding=false;
        const bool forced=owner.getProperty("Ath9kForceWoW")==kOSBooleanTrue;
        owner.setProperty("Ath9kFamilyWoWForced",forced&&!wowOEM);
        const bool passiveWake=(wowOEM||forced)&&authorizedLink&&configured&&!dfs.home&&!servicePeriod&&
            !periodicCalDeadline&&!nfLoadDeadline&&!nfMeasurementDeadline&&!ps.exitNeeded&&
            ps.phase!=FamilyPS::Phase::Entering&&ps.phase!=FamilyPS::Phase::Exiting&&
            !rxContinuationPending&&!rxHigh.continuationBytes&&!rxLow.continuationBytes&&
            (!security||(security->authorized&&!security->pairRekey))&&!(external&&external->active)&&
            background.phase==Visit::None&&
            !csaPending&&!csaResuming&&!retune&&!scan&&board.enhanced&&owner._chip->pcie&&
            !leaving&&!txInFlight&&!txCount;
        externalScanDone(Ath9kScanSuspended);
        if(external&&external->active){
            externalClose(4,"system-suspend");
            AthSecurity::wipe(&profile,sizeof(profile));
        }
        if(scan)++scanSerial;
        const bool openNative=passiveWake&&profile.security==Ath9kOpen&&!security;
        const bool unicast=passiveWake&&owner.getProperty("Ath9kWakeOnUnicast")==kOSBooleanTrue;
        const bool disconnect=passiveWake&&owner.getProperty("Ath9kWakeOnDisconnect")==kOSBooleanTrue;
        const bool magic=openNative&&owner.getProperty("Ath9kWakeOnMagicPacket")==kOSBooleanTrue;
        const bool beaconMiss=passiveWake&&owner.getProperty("Ath9kWakeOnBeaconMiss")==kOSBooleanTrue;
        const bool idle=stopDMA();
        clearSoftware();cancelTimer();
        if(idle&&!quarantined)refreshASPM();
        magicArmed=(magic||beaconMiss||disconnect||unicast)&&idle&&!quarantined&&
            ath_family_wow_patterns(hal,magic,beaconMiss,disconnect,unicast);
        const unsigned requested=unsigned(owner.getProperty("Ath9kWakeOnMagicPacket")==kOSBooleanTrue)|
            (unsigned(owner.getProperty("Ath9kWakeOnBeaconMiss")==kOSBooleanTrue)<<1)|
            (unsigned(owner.getProperty("Ath9kWakeOnDisconnect")==kOSBooleanTrue)<<2)|
            (unsigned(owner.getProperty("Ath9kWakeOnUnicast")==kOSBooleanTrue)<<3);
        const unsigned armedMask=magicArmed?unsigned(magic)+2U*unsigned(beaconMiss)+4U*unsigned(disconnect)+8U*unsigned(unicast):0U;
        if(requested!=armedMask)++wowFallbacks;
        owner.setProperty("Ath9kFamilyWoWUnavailable",requested&~armedMask,8);
        owner.setProperty("Ath9kFamilyWoWTriggers",armedMask,8);
        owner.setProperty("Ath9kFamilySleepReady",idle&&!quarantined&&(magicArmed||ath_family_sleep(hal)));
        scan=retune=false;reconnecting=Recovery::None;phase=Ath9kSleeping;
        owner._devicePowerOn=false;publish();return;
    }
    owner._devicePowerOn=true;
    owner._pci->setMemoryEnable(true);
    if(!quarantined)refreshASPM();
    if(quarantined||!busMaster(false)||!ath_family_wake(hal)){fail("family-wake-failed");return;}
    if(magicArmed){
        const auto reason=ath_family_magic_resume(hal);magicArmed=false;
        owner.setProperty("Ath9kFamilyWoWTriggers",UInt64(0),8);
        if(reason==UINT32_MAX){fail("family-wow-resume-failed");return;}
        owner.setProperty("Ath9kFamilyWoWReason",reason,32);
        // These bits are the HAL wake result, not the request mask.
        if(reason&1U)++wakePattern;
        if(reason&2U)++wakeMagic;
        if(reason&8U)++wakeBeacon;
        if(!(reason&11U)||(reason&~11U))++wakeUnknown;
        owner.setProperty("Ath9kFamilyWoWReasonValid",(reason&11U)!=0&&!(reason&~11U));
    }
    phase=Ath9kIdle;
    ++owner._resetGeneration;
    ++resumeCount;
    resumeAt=now();resumePending=profile.ssidLength!=0; // D0 may precede networkEnable(true).
    resumeProfile();
    publish();
}
