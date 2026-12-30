// Included once after the private station class in Ath9kPCIFamilies.cpp.

inline bool Ath9kFamilyStation::backgroundBlocksData()const
{
    return background.phase!=Visit::None&&background.phase!=Visit::Home;
}

inline IOReturn Ath9kFamilyStation::startBackground(const Ath9kControlRequest &q,uint64_t selection)
{
    if(dfs.home)return kIOReturnUnsupported;
    if((q.flags&~uint32_t(Ath9kScanActive|Ath9kScanBackground|Ath9kScanInclude5GHz))||
       !(q.flags&Ath9kScanBackground))return kIOReturnUnsupported;
    if(!owner._devicePowerOn||!running||!authorizedLink||quarantined)return kIOReturnNotReady;
    if(periodicCalDeadline||(shared9287&&!calibrated)||background.phase!=Visit::None||scan||retune||csaPending||csaResuming||leaving)return kIOReturnBusy;
    if(q.ssidLength>32||(q.ssidLength&&!(q.flags&Ath9kScanActive))||(q.channel&&!Ath9kChannelBit(q.channel))||
       ((q.country[0]||q.country[1])&&memcmp(q.country,country,2)))return kIOReturnBadArgument;
    const uint64_t requested=selection?selection:q.channel?Ath9kChannelBit(q.channel):
        q.flags&Ath9kScanInclude5GHz?rxMask:rxMask&ATH9K_CHANNEL_MASK_2GHZ;
    if(!(requested&rxMask))return kIOReturnNotPermitted;
    background=Background();
    scanProbe=Ath9k::ActiveScan::State();
    scanProbe.requested=(q.flags&Ath9kScanActive)!=0;
    scanProbe.length=uint8_t(q.ssidLength);
    memcpy(scanProbe.ssid,q.ssid,q.ssidLength);
    background.phase=Visit::Home;background.home=channel;
    background.until=now();
    scanRequestedMask=requested&rxMask;
    scanCompletedMask=scanRequestedMask&Ath9kChannelBit(channel);
    background.remaining=scanRequestedMask&~scanCompletedMask;
    if(!background.remaining){
        background.until+=kBGDwellMs;
        background.passiveFallback=scanProbe.requested;
    }
    if(!delay(1))return kIOReturnError;
    return kIOReturnSuccess;
}

inline bool Ath9kFamilyStation::queuePowerNotice(bool sleeping,uint64_t t)
{
    const auto n=station.header(frame,sizeof(frame),sleeping?0x1148:0x0148);
    if(!n||!queueFrame(frame,n,true))return false;
    queuedTX(txCount-1).powerNotice=sleeping?1:2;
    background.completion=background.ack=false;
    background.phase=sleeping?Visit::SleepNotice:Visit::WakeNotice;
    background.until=t+kBGHandshakeMs;
    return submit(t);
}

inline void Ath9kFamilyStation::finishBackground()
{
    const bool success=!background.cancel;
    if(background.passiveFallback)++backgroundFallbacks;
    scanProbe=Ath9k::ActiveScan::State();
    const auto result=success?(background.passiveFallback?Ath9kScanPassiveFallback:Ath9kScanComplete):Ath9kScanCancelled;
    background=Background();
    ath_family_cache_home_calibration(hal,false);
    ++scanSerial;
    if(success)++backgroundCompletions;
    externalScanDone(result);
    publish();
}

inline bool Ath9kFamilyStation::backgroundFailure(const char *reason)
{
    ++backgroundFailures;
    recoverRuntime(Recovery::Background,reason);
    return false;
}

inline bool Ath9kFamilyStation::serviceBackground(uint64_t t)
{
    switch(background.phase){
    case Visit::None:
        return true;
    case Visit::Home:
        if(background.cancel||!authorizedLink||(!background.remaining&&t>=background.until)){
            if(!authorizedLink)background.cancel=true;
            finishBackground();return true;
        }
        if(background.remaining&&t>=background.until){background.phase=Visit::Drain;background.until=t+kBGHandshakeMs;}
        return true;
    case Visit::Drain:
        if(background.cancel||t>=background.until){background.cancel=true;finishBackground();return true;}
        if(txCount||txInFlight||nfLoadDeadline||nfMeasurementDeadline||periodicCalDeadline)return true;
        return queuePowerNotice(true,t)||backgroundFailure("family-background-sleep-notice");
    case Visit::SleepNotice:
        if(!background.completion&&t<background.until)return true;
        if(!background.completion)return backgroundFailure("family-background-sleep-timeout");
        if(!background.ack||background.cancel){
            background.cancel=true;
            return queuePowerNotice(false,t)||backgroundFailure("family-background-wake-notice");
        }
        if(txCount||txInFlight)return backgroundFailure("family-background-tx-not-empty");
        {
            const auto target=Ath9kChannelAt(unsigned(__builtin_ctzll(background.remaining)));
            background.remaining&=~Ath9kChannelBit(target);
            ath_family_cache_home_calibration(hal,true);
            if(const auto *reason=tune(target,false,true))return backgroundFailure(reason);
            ++backgroundVisits;
            background.phase=Visit::Away;
            background.until=now()+kBGDwellMs;
        }
        return true;
    case Visit::Away:
        // Off-channel service never enables station ACK or sends user data.
        // Do not extend the visit for calibration. Allow only one broadcast
        // probe and leave time for its completion before the PM=0 notice.
        if(scanTX&&!background.cancel&&!scanProbe.submitted&&t+15<background.until){
            if(!calibrated&&t>=nextCal){
                const auto result=ath_family_calibrate(hal,false);
                if(result<0){
                    if(ath_family_last_failed_register(hal))return backgroundFailure("family-background-iq");
                    scanTX=false;background.passiveFallback=true;
                }else calibrated=result>0;
                nextCal=t+3;
            }
            if(scanTX&&calibrated&&!txInFlight&&!ath_family_rf_killed(hal)){
                if(!txCount){
                    const auto length=scanProbe.probe(frame,sizeof(frame),board.mac,channel,t,true);
                    if(!length||!queueFrame(frame,length,true))return backgroundFailure("family-background-probe");
                }
                if(!submit(t))return backgroundFailure("family-background-submit");
                if(scanProbe.submitted)++backgroundProbes;
            }
        }
        if(t<background.until&&!background.cancel)return true;
        if(scanProbe.requested&&!scanProbe.submitted)background.passiveFallback=true;
        if(txCount){
            if(txCount!=1||!scanTX||queuedTX().bytes[0]!=0x40)return backgroundFailure("family-background-queue");
            txCount=0;
        }
        if(txInFlight){
            if(t<background.until+50)return true;
            return backgroundFailure("family-background-drain");
        }
        if(t>=background.until)scanCompletedMask|=Ath9kChannelBit(channel);
        if(const auto *reason=tune(background.home,true,true))return backgroundFailure(reason);
        background.phase=Visit::Resume;
        background.until=now()+kBGReturnMs;
        return true;
    case Visit::Resume:
        if(calibrated&&acking)return queuePowerNotice(false,t)||backgroundFailure("family-background-wake-notice");
        if(t>=background.until)return backgroundFailure("family-background-home-calibration-timeout");
        return true;
    case Visit::WakeNotice:
        if(!background.completion&&t<background.until)return true;
        if(!background.completion||!background.ack)return backgroundFailure("family-background-wake-unacknowledged");
        background.phase=Visit::Home;
        background.until=t+kBGHomeGapMs;
        if(background.cancel||!background.remaining)finishBackground();
        if(owner._networkSink.writable)owner._networkSink.writable(owner._networkSink.context);
        return true;
    }
    return false;
}
