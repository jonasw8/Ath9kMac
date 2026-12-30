// Included once after the private station class in Ath9kPCIFamilies.cpp.

inline bool Ath9kFamilyStation::recycleLegacy(unsigned complete)
{
    if(hold!=kNoSlot){
        if(hold>=kLegacyRXSlots||tail>=kLegacyRXSlots||hold==complete||hold==tail)
            return dmaFault("family-legacy-rx-ownership");
        if(!ath_family_rx_descriptor(snapshot,0,rxAddress[hold]))return dmaFault("family-legacy-rx-address");
        if(dma->writeBytes(hold*kDescriptorBytes,snapshot,sizeof(snapshot))!=sizeof(snapshot))return dmaFault("family-legacy-rx-recycle-write");
        OSSynchronizeIO();
        const uint32_t address=descAddress[hold];
        if(dma->writeBytes(tail*kDescriptorBytes,&address,sizeof(address))!=sizeof(address))return dmaFault("family-legacy-rx-tail-write");
        OSSynchronizeIO();
        tail=hold;
        if(!ath_family_rx_kick(hal))return dmaFault("family-legacy-rx-kick");
    }
    hold=complete;
    return true;
}

inline AthFamilyResult Ath9kFamilyStation::edmaRXProgress(size_t buffer)
{
    uint32_t done=0;
    if(dma->readBytes(buffer+AthFamilyRxDoneOffset,&done,sizeof(done))!=sizeof(done))return AthFamilyFault;
    const auto status=ath_family_rx_done(done);
    if(status==AthFamilyFault)++rxStatusInvalidRecords;
    return status;
}

inline bool Ath9kFamilyStation::drain(RxQueue &queue,bool high,unsigned budget,uint64_t deadlineUs)
{
    const auto drainMs=now();
    unsigned consumed=0;
    bool timeBudgetHit=false;
    for(;running&&queue.count&&consumed<budget;++consumed){
        // A descriptor may release buffered MPDUs. Yield between
        // descriptors and always give each nonempty FIFO a turn.
        if(consumed&&deadlineUs&&workClockUs()>=deadlineUs){timeBudgetHit=true;break;}
        const auto index=queue.slot();
        if(!board.enhanced&&index==hold)break;
        const size_t buffer=kRXBuffers+index*kBufferBytes;
        AthFamilyRX rx={};
        bool lost=false;
        if(board.enhanced){
            const auto progress=edmaRXProgress(buffer);
            if(progress==AthFamilyPending)break;
            if(progress==AthFamilyFault)return false;
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if(dma->readBytes(buffer,snapshot,board.rxStatusBytes)!=board.rxStatusBytes)return false;
            OSSynchronizeIO();
            if(ath_family_rx_status(hal,snapshot,&rx)!=AthFamilyComplete){
                ++rxStatusInvalidRecords;
                return false;
            }
        }else{
            auto progress=readLegacyStatus(index);
            if(progress==LegacyRead::Fault)return false;
            if(progress==LegacyRead::Deferred)break;
            if(progress==LegacyRead::Pending){
                // Only the software link can be inspected before DONE.
                const auto next=(index+1)%queue.count;
                if(next==hold)break;
                uint32_t linkAddress=0;
                if(dma->readBytes(index*kDescriptorBytes,&linkAddress,sizeof(linkAddress))!=sizeof(linkAddress))
                    return dmaFault("family-legacy-rx-link-read");
                if(!linkAddress)break;
                if(linkAddress!=descAddress[next])return dmaFault("family-legacy-rx-link-invalid");
                const auto after=readLegacyStatus(next);
                if(after==LegacyRead::Fault)return false;
                if(after!=LegacyRead::Complete)break;
                // As in ath_get_next_rx_buf(), check the original again.
                // A changing snapshot is never proof of a lost completion.
                progress=readLegacyStatus(index);
                if(progress==LegacyRead::Fault)return false;
                if(progress==LegacyRead::Deferred)break;
                lost=progress==LegacyRead::Pending;
            }
            if(lost)++rxLostDone;
            else if(ath_family_rx_status(hal,snapshot,&rx)!=AthFamilyComplete)
                return dmaFault("family-legacy-rx-decode");
        }
        events.add({drainMs,owner._resetGeneration,uint16_t(index),Receive,uint8_t(high),16,
                    1,0,0,rx.rate,uint8_t(rx.errors|(lost?128U:0U)|(rx.bad?64U:0U))});
        if(!receiveDMA(queue,buffer+board.rxStatusBytes,rx,lost))return false;
        if(!running)return true; // A reentrant disable can revoke DMA.
        if(dfs.home&&stopDFS(now()))return true;
        if(board.enhanced){
            memset(snapshot,0,board.rxStatusBytes);
            if(dma->writeBytes(buffer,snapshot,board.rxStatusBytes)!=board.rxStatusBytes)return false;
            OSSynchronizeIO();
            if(!ath_family_rx_push(hal,rxAddress[index],high))return false;
        }else if(!recycleLegacy(index))return false;
        queue.advance();++rxDescriptors;
        if(retune)return true;
    }
    if(!high&&consumed>rxDrainPeak)rxDrainPeak=consumed;
    if(deadlineUs&&queue.count&&(consumed==budget||timeBudgetHit)){
        if(timeBudgetHit)++rxTimeBudgetHits;
        else ++rxBudgetHits;
        // On legacy hardware, leave ownership checks to readLegacyStatus on
        // the next pass. Never speculatively read the held descriptor.
        if(!board.enhanced){
            rxContinuationPending|=queue.slot()!=hold;
            return true;
        }
        const auto next=edmaRXProgress(kRXBuffers+queue.slot()*kBufferBytes);
        if(next==AthFamilyFault)return false;
        rxContinuationPending|=next==AthFamilyComplete;
    }
    return true;
}

inline bool Ath9kFamilyStation::receiveDMA(RxQueue &queue,size_t offset,const AthFamilyRX &rx,bool lost)
{
    if(rx.errors&AthFamilyRXCRC)++rxCRC;
    if(rx.errors&AthFamilyRXPHY)++rxPHY;
    if(rx.errors&AthFamilyRXDecrypt)++rxDecrypt;
    if(rx.errors&AthFamilyRXMIC)++rxMIC;
    const size_t previous=queue.continuationBytes;
    const size_t length=previous+rx.bytes;
    if(surveyMode!=AthSurveyOff&&rx.errors==AthFamilyRXPHY&&!lost&&!queue.discard&&
       !previous&&!rx.more&&length>=3&&length<=kBufferBytes-board.rxStatusBytes&&length<=sizeof(rfFrame)){
        if(dma->readBytes(offset,rfFrame,length)!=length)return false;
        OSSynchronizeIO();
        if(surveyMode==AthSurveyFFT){
            if(Ath9k::Spectral::ht20(rx.phyCode,rfFrame,length,spectralPeak)){
                spectralChannel=channel;++spectralSamples;
            }else if(Ath9k::Spectral::ht40(rx.phyCode,rfFrame,length,widePeak)){
                spectralPeak=widePeak.lower.magnitude>widePeak.upper.magnitude?widePeak.lower:widePeak.upper;
                spectralChannel=channel;++spectralWide;++spectralSamples;
            }else{++spectralRejected;return true;}
            if(streamingFFT&&(length==63||length==138)){
                spectrum.capture(rfFrame,length,rx.timestamp);spectrumChannel=channel;
            }
        }else if(const auto width=Ath9k::Spectral::primaryPulse(rx.phyCode,rfFrame,length)){
            radarWidth=width;radarChannel=channel;++radarPulses;
            if(const auto *match=radarDetector.sample(rx.timestamp,width,rx.fastClock,
                width>=58&&Ath9k::Spectral::chirped(rfFrame,length,secondary))){
                ++radarTrains;radarTrainRegion=match->region;radarTrainType=match->id;
                radarTrainChannel=channel;
                if(observation.state==Ath9k::DFSClient::Observation::Listening){
                    observation.radar();stageAt=now();
                }
                dfs.vacate(channel,now(),"family-dfs-radar",true);
            }
        }
        return true;
    }
    const bool invalid=lost||queue.discard||!rx.bytes||rx.bytes>kBufferBytes-(board.enhanced?board.rxStatusBytes:4U)||
        length>sizeof(rfFrame)||(rx.more&&(length>sizeof(queue.continuation)||
            (rx.errors&(AthFamilyRXCRC|AthFamilyRXPHY|AthFamilyRXMIC))))||
        (!rx.more&&length<4);
    if(invalid){
        if(observation.state==Ath9k::DFSClient::Observation::Listening){
            observation.interrupt();stageAt=now();
        }
        queue.continuationBytes=0;
        queue.discard=lost||rx.more;
        ++rxDMAInvalid;++rxDrops;
        fragments.reset();
        return true;
    }
    if(rx.more){
        if(dma->readBytes(offset,queue.continuation+previous,rx.bytes)!=rx.bytes)return false;
        OSSynchronizeIO();
        queue.continuationBytes=length;
        return true;
    }
    queue.continuationBytes=0;
    if(rx.bad&&!(rx.cryptoOnly&&security)){++rxDrops;return true;}
    if(previous)memcpy(rfFrame,queue.continuation,previous);
    if(dma->readBytes(offset,rfFrame+previous,rx.bytes)!=rx.bytes)return dmaFault("family-rx-payload-read");
    OSSynchronizeIO();
    if(rx.bad&&(length<48||!(rfFrame[1]&0x40U))){++rxDrops;return true;}
    if(previous)++rxDMAAssembled;
    return receive(rfFrame,length-4,rx,now());
}

inline void Ath9kFamilyStation::deliverEthernet(const uint8_t *bytes,size_t length)
{
    if(!running||!authorizedLink||length<14||(bytes[12]==0x88&&bytes[13]==0x8e))return;
    auto &sink=owner._networkSink;
    if(sink.accept&&sink.accept(sink.context,bytes,length)){
        ++ethernetRX;ethernetRXBytes+=length;
        if(usesTrafficPolling()&&authorizedLink)trafficPollUntil=now()+kTrafficPollHoldMs;
    }else ++rxDeliveryDrops;
}

inline bool Ath9kFamilyStation::blockAckReady()const
{
    return authorizedLink&&configured&&stationReady()&&acking&&station.htActive&&!leaving;
}

inline void Ath9kFamilyStation::deliverReordered(void *context,const uint8_t *p,size_t n,const Ath9k::RXReorder::CryptoTag &tag)
{
    auto &s=*static_cast<Ath9kFamilyStation *>(context);
    if(s.running&&s.blockAckReady()&&!s.rxDeliveryFailed)
        s.rxDeliveryFailed=!s.receiveOrderedData(p,n,s.now(),tag);
}

inline bool Ath9kFamilyStation::peerHTAction(const uint8_t *p,size_t n)
{
    if(n!=27||p[0]!=0xd0||p[24]!=7||!authorizedLink||!station.htActive||
       (p[1]&0xc7U)||(p[22]&15U)||!Station::equal(p+4,board.mac,6)||
       !Station::equal(p+10,station.config.bssid,6)||!Station::equal(p+16,station.config.bssid,6))
        return false;
    if(!p[25]){
        const bool old=station.txWide();
        if(!station.notifyWidth(p,n))return false;
        peerRatesChanged|=old!=station.txWide();
    }else if(p[25]==1){
        auto &peer=station.htPeer;
        if(p[26]!=0&&p[26]!=1&&p[26]!=3)return false;
        const uint8_t smps=p[26]==0?3:p[26]==1?0:1;
        if(!peer.advertisedMCS)peer.advertisedMCS=peer.rxMCS;
        const auto mask=smps==0?peer.advertisedMCS&255U:peer.advertisedMCS;
        if(!mask)return false;
        peerRatesChanged|=smps!=peer.smps;
        peer.smps=smps;peer.rxMCS=mask;
    }else return false;
    return true;
}

inline bool Ath9kFamilyStation::receiveBlockAckAction(const uint8_t *p,size_t n,uint64_t t)
{
    if(!blockAckReady()||p[0]!=0xd0||(p[1]&0xc7U)||(p[22]&15U)||!Station::equal(p+4,board.mac,6)||
       !Station::equal(p+10,station.config.bssid,6)||!Station::equal(p+16,station.config.bssid,6))return true;
    const auto *body=p+24;
    const size_t length=n-24;
    if(body[1]==2){
        unsigned tid=0;bool originator=false;
        if(blockAck.receiveDelete(body,length,tid,originator,t)){
            const auto keep=uint16_t(~(1U<<tid));
            if(originator){
                reorder.stop(tid);rxBATIDs&=keep;pendingRXDelete&=keep;
            }else pendingTXDelete&=keep;
        }
    }else if(body[1]==1){
        (void)blockAck.response(body,length,t);
    }else if(body[1]==0&&length>=9&&txCount<kPendingLimit){
        const auto header=station.header(frame,sizeof(frame),0xd0);
        bool changed=false;unsigned tid=0;
        const auto response=blockAck.receiveRequest(body,length,frame+header,changed,tid,t,
            largeReceiveWindow()?kRXBAWindow:kLegacyRXBAWindow);
        if(!response)return true;
        if(changed){
            const auto &agreement=blockAck.rx[tid];
            pendingRXDelete&=uint16_t(~(1U<<tid));
            if(reorder.start(tid,agreement.sequence,agreement.window)){
                rxBATIDs|=uint16_t(1U<<tid);
                const unsigned allocated=windowCount();
                if(allocated>rxWindowPeak)rxWindowPeak=allocated;
                ++rxBAAgreements;
            }else{
                ++rxWindowFailures;
                reorder.stop(tid);blockAck.rx[tid]=Ath9k::BlockAck::RX();
                rxBATIDs&=uint16_t(~(1U<<tid));
                Station::put16(frame+header+3,37);
            }
        }
        if(!queueFrame(frame,header+response,true))return false;
    }
    return true;
}

inline bool Ath9kFamilyStation::receiveBlockAckRequest(const uint8_t *p,size_t n,uint64_t t)
{
    if(!blockAckReady()||n!=20||p[0]!=0x84||
       !Station::equal(p+4,board.mac,6)||!Station::equal(p+10,station.config.bssid,6))return true;
    const uint16_t control=Station::le16(p+16),sequence=Station::le16(p+18);
    if((control&0x0fffU)!=4U||(sequence&15U))return true;
    const unsigned tid=control>>12;
    if(rxBATIDs&(1U<<tid)){
        blockAck.rx[tid].lastActivity=t;
        reorder.bar(tid,sequence>>4,this,nullptr);
    }
    return !rxDeliveryFailed;
}

inline bool Ath9kFamilyStation::receive(const uint8_t *p,size_t n,const AthFamilyRX &rx,uint64_t t)
{
    if(!n)return true;
    const auto kind=p[0]&kManagementType;
    if(kind==0xd4&&n==10&&dyn.active&&!rx.bad&&!rx.errors&&Station::equal(p+4,board.mac,6))
        dyn.feed(false,rx.timestamp,t);
    if(kind==0x84)return receiveBlockAckRequest(p,n,t);
    if(n<24)return true;
    // The live radio must have delivered a complete FCS-clean frame in
    // this tune. A cached BSS or the preceding scan is not RX evidence.
    if(initial9287&&!rx.bad&&!rx.errors&&cal9287Generation==owner._resetGeneration){
        cal9287.rxSeen=true;
        ++cal9287.rxFrames;
        if(cal9287.iqStarts&&!cal9287.retryPending&&!cal9287.nfRefreshing){
            if(rx.rate&0x80U)++cal9287.iqHT;
            else if(rx.rate>=0x08U&&rx.rate<=0x0fU)++cal9287.iqOFDM;
            else if(rx.rate>=0x18U&&rx.rate<=0x1eU)++cal9287.iqCCK;
        }
    }
    if(dfs.home&&kind==0xd0&&n>=26&&!(station.config.externalMLME&&external&&external->active)&&!(p[1]&0x40U)&&Station::equal(p+10,station.config.bssid,6)&&
       Station::equal(p+16,station.config.bssid,6)&&((p[24]==0&&p[25]==4)||(p[24]==4&&p[25]==4))){
        dfs.vacate(channel,t,"family-dfs-switch-action",true);
        return true;
    }
    if(kind==0x80||kind==0x50){
        Discovery::Announcement announcement;
        if(!Discovery::parse(p,n,channel,Discovery::signalDbm(int8_t(rx.rssi)),t,announcement,true)){
            if(announcement.missingChannel)++missingChannel;
            if(announcement.adjacent)++adjacentChannel;
            return true;
        }
        if(kind==0x50&&!Station::equal(p+4,board.mac,6))return true;
        announcement.constrainLocalPower(country);
        if(announcement.missingChannel){
            ++missingChannel;cache.observe(announcement.bss);return true;
        }
        // A directed response, an adjacent-channel sighting or an AP
        // announcing evacuation must not grant (or extend) client TX.
        if(kind==0x80&&dfsEnabled()&&Ath9kChannelIsDFS(channel)&&
           Station::equal(p+10,announcement.bss.bssid,6)){
            auto &b=announcement.bss;
            const bool target=dfs.home==channel&&Station::equal(b.bssid,station.config.bssid,6);
            const auto &hint=announcement.power;
            const bool vacating=announcement.csa||announcement.quietElement;
            const bool qualified=surveyMode==AthSurveyRadar&&announcement.channelDeclared&&
                !announcement.invalidPower&&!(p[1]&0x43U)&&p[4]==255&&p[5]==255&&p[6]==255&&p[7]==255&&p[8]==255&&p[9]==255&&
                (p[34]&3U)==1U&&b.ssidLength&&!vacating&&dfs.clear(channel,t)&&
                (!hint.country[0]||(!memcmp(hint.country,country,2)&&hint.ceiling));
            if(qualified)b.flags|=Ath9kBSSDFSClient;
            if(target){
                if(!qualified||!dfs.matches(b,channel,station.config.bssid,station.config.ssid,station.config.ssidLength)||
                   hint.ceiling<dfs.power||!dfs.renew(t)){
                    dfs.vacate(channel,t,vacating?"family-dfs-evacuation":"family-dfs-peer-changed",announcement.csa);
                    return true;
                }
                if(!acking&&calibrated)nextCal=t;
            }
        }
        if(external&&external->scanState==Ath9kAdvancedState::ScanRunning)
            externalEvent(Ath9kEventBSS,p,n,announcement.bss.rssi);
        const bool broadcast=p[4]==255&&p[5]==255&&p[6]==255&&p[7]==255&&p[8]==255&&p[9]==255;
        const bool powerFrame=!rx.bad&&!rx.errors&&!(p[1]&0xc7U)&&!(p[22]&15U)&&
            (p[34]&3U)==1U&&(kind==0x50||broadcast)&&announcement.power.country[0]&&
            !memcmp(announcement.power.country,country,2);
        cache.observe(announcement.bss,nullptr,powerFrame?announcement.power:Discovery::PowerHint());
        const bool homePower=powerFrame&&configured&&!scan&&!leaving&&!dfs.home&&
            background.phase!=Visit::Away&&channel==announcement.bss.channel&&
            Station::equal(station.config.bssid,announcement.bss.bssid,6);
        ++beacons;
        if(initial9287&&cal9287.iqStarts&&cal9287Generation==owner._resetGeneration&&
           !rx.bad&&!rx.errors&&kind==0x80&&configured&&!announcement.csa&&!announcement.quietElement&&
           announcement.channelDeclared&&announcement.bss.channel==channel&&
           Station::equal(p+10,station.config.bssid,6)&&Station::equal(announcement.bss.bssid,station.config.bssid,6))
            cal9287.targetBeaconMs=t;
        if(kind==0x80&&configured&&station.config.secondary&&channel<=Ath9kChannels2GHz){
            const Ath9k::ChannelSpec home{station.config.channel,station.config.secondary};
            coexistence.beacon(p,n,channel,home,t,
                Station::equal(announcement.bss.bssid,station.config.bssid,6));
        }
        if(configured&&kind==0x80&&stationReady()&&!leaving&&background.phase!=Visit::Away){
            if(t<tkipBlockedUntil&&station.config.secure&&station.phase==Station::Phase::Searching&&
               announcement.bss.security==Ath9kWPA2PSK&&(announcement.bss.flags&Ath9kBSSRSNGroupTKIP)&&
               Station::equal(announcement.bss.bssid,station.config.bssid,6)){
                fail("family-tkip-countermeasures");return true;
            }
            const bool peer=broadcast&&!rx.bad&&!rx.errors&&!(p[22]&15U)&&!(p[1]&0x84U)&&station.beacon(p,n,t);
            if(peer){
                peerRSSI=announcement.bss.rssi;
                if(int8_t(rx.rssi)>=0){
                    peerSignalAt=t;
                    ath_family_ani_beacon(hal,int8_t(rx.rssi));
                }
                if(csaResuming)csaBeaconSeen=true;
            }
            if(peer&&(authorizedLink||csaResuming)&&!dfs.home){
                if(ps.enabled){
                    FamilyPS::Beacon current;
                    if(FamilyPS::observe(p,n,station.aid,Ath9k::ChannelSpec{channel,0}.controlMHz(),
                        owner._resetGeneration,t,current))ps.beacon=current;
                    else ps.exitNeeded=true;
                }
                const auto requested=secondary>0?16U:32U;
                if(announcement.csa&&(announcement.nextChannel!=channel||announcement.quiet)){
                    const auto &dest=announcement.nextPower;
                    const uint8_t cap=dest.country[0]&&!memcmp(dest.country,country,2)?dest.ceiling:255;
                    // A countdown may also withdraw the extension on the
                    // current channel. Keep the destination and deadline, but
                    // block wide data immediately, even for a mode-0 CSA.
                    const bool withdraw=secondary&&announcement.hasHTOperation&&
                        !(announcement.bss.flags&requested);
                    if(withdraw)forceHT20=true;
                    if(!announceSwitch(announcement.nextChannel,announcement.count,announcement.quiet||withdraw,cap,t))
                        return false;
                }else if(!announcement.quietElement){
                    if(!cancelSwitch(t))return false;
                    if(secondary&&!(announcement.bss.flags&requested)){
                        forceHT20=true;
                        if(!prepareChannelSwitch(channel,t,true))return false;
                    }
                }
                // Only a complete, explicit beacon from this associated AP can
                // revoke the previous cap. Cache expiry and probes cannot.
                // Quiesce before changing the profile. followChannelSwitch()
                // repeats the regulatory and board checks before programming TX.
                const auto &hint=announcement.power;
                if(homePower&&authorizedLink&&calibrated&&!csaPending&&!csaResuming&&
                   !announcement.csa&&!announcement.quietElement&&!periodicCalDeadline&&
                   !txControlActive&&background.phase==Visit::None&&
                   (!security||(security->authorized&&!security->pairRekey))&&
                   stationPowerGeneration==owner._resetGeneration&&hint.replaces(powerSources)){
                    const unsigned next=cache.cappedPower(profile.bssid,channel,country,t,
                                                          requestedStationPower,secondary);
                    if(next>profile.powerLimitTwiceDb&&next<=hint.forWidth(secondary)){
                        if(!prepareChannelSwitch(channel,t,true))return false;
                        profile.powerLimitTwiceDb=next;
                        if(!delay(1))return false;
                    }
                }
            }
        }
        // Enforce a newly learned limit even before the first valid IQ sample.
        if(homePower&&!stationPowerReady())return true;
    }
    if(!configured||!stationReady()||!acking||leaving||csaResuming||background.phase==Visit::Away)return true;
    Ath9k::RXReorder::CryptoTag tag;
    if((p[1]&0x40U)&&rx.authenticatedCCMP){
        tag.decrypted=true;tag.index=rx.keyIndex;tag.epoch=hwRXEpoch;
        if(!matchingHardwareRXKey(tag)){++hwRXRejected;return true;}
    }
    if((p[0]&0x0cU)==0){
        if(kind==0xd0&&n>=29&&station.config.secondary&&!(p[1]&0xc7U)&&!(p[22]&15U)&&
           Station::equal(p+10,station.config.bssid,6)&&Station::equal(p+16,station.config.bssid,6)&&
           ((p[4]&1U)||Station::equal(p+4,board.mac,6))&&coexistence.action(p,n,t))return true;
        if(station.config.externalMLME&&externalManagement(p,n,t,tag))return true;
        if(kind==0xd0&&!station.config.externalMLME&&!rx.bad&&!rx.errors&&switchAction(p,n,t,false))return true;
        if(kind==0xd0&&peerHTAction(p,n))return true;
        if(kind==0xd0&&n>=26&&p[24]==3)return receiveBlockAckAction(p,n,t);
        if(kind!=0x80)station.managementFrame(p,n,t);
        return true;
    }
    if((p[0]&0x0fU)!=8||(p[1]&3U)!=2||
       !Station::equal(p+10,station.config.bssid,6)||
       (!(p[4]&1U)&&!Station::equal(p+4,board.mac,6)))return true;
    // A QoS Null has no LLC payload. Some chips keep the two DMA pad bytes.
    const bool qosNull=p[0]==0xc8;
    if(qosNull){
        if((n!=26&&n!=28)||(p[1]&0xc4U)||(p[22]&15U)||(p[4]&1U)||
           (p[24]&0x8fU)>7||rx.aggregate||!authorizedLink||!servicePeriod)return true;
    }else if(p[0]&0x80U){
        if(n<30||(p[1]&0x80U))return true;
        memmove(rfFrame+26,rfFrame+28,n-28);
        n-=2;p=rfFrame;
    }
    const bool qos=(p[0]&0x80U)!=0;
    if(ps.enabled){
        ps.activity(t);
        if(servicePeriod&&qos&&!qosNull&&!(p[4]&1U))uapsdData=true;
        if(servicePeriod&&qos&&(p[24]&0x10U)&&!(p[4]&1U)){
            servicePeriod=false;++uapsdEOSP;psLosses=0;psRetryAt=0;
            nextTrigger=t+uapsdPolicy.delivered(!uapsdData,(p[1]&0x20U)!=0);
        }
    }
    if(qosNull)return true;
    const unsigned tid=qos?p[24]&15U:0;
    const bool useReorder=blockAckReady()&&qos&&!(p[4]&1U)&&(rxBATIDs&(1U<<tid))&&
        (!security||((p[1]&0x40U)&&security->authorized&&!security->pairRekey));
    if(rx.aggregate){
        // We advertise immediate Block Ack with A-MSDU-in-A-MPDU clear.
        if(!useReorder||(p[24]&0x80U)){++rxDrops;return true;}
        ++rxAMPDUSubframes;
        if(!rx.moreAggregate)++rxAMPDUs;
    }
    const uint32_t rate=!(p[4]&1U)?Ath9k::HT20::frameRateKbps(rx.rate,rx.shortGI,rx.wide):0;
    tag.phyRateKbps=rate;
    if(useReorder){
        reorder.taggedDeliver=deliverReordered;
        if(reorder.accept(tid,p,n,t,this,nullptr,tag)&&blockAck.rx[tid].active)
            blockAck.rx[tid].lastActivity=t;
        return !rxDeliveryFailed;
    }
    return receiveOrderedData(p,n,t,tag);
}

inline bool Ath9kFamilyStation::receiveOrderedData(const uint8_t *p,size_t n,uint64_t t,const Ath9k::RXReorder::CryptoTag &tag)
{
    const auto rate=tag.phyRateKbps;
    const bool encrypted=(p[1]&0x40U)!=0;
    const bool tkipGroup=encrypted&&security&&(p[4]&1U)&&
        security->supplicant.keys.groupCipher==AthSecurity::GroupCipher::TKIP;
    if(encrypted){
        if(!security)return true;
        if(tag.decrypted){
            n=!tkipGroup&&matchingHardwareRXKey(tag)?
                Ath9k::CCMP::decryptHardware(security->ccmp,p,n,security->receiveFrame,
                    sizeof(security->receiveFrame),tag.index,tag.epoch,hwRXEpoch):0;
            if(n)++hwRXFrames;else ++hwRXRejected;
        }else if(tkipGroup){
            if(!authorizedLink||!security->authorized||security->pairRekey)return true;
            const auto result=Ath9k::TKIP::decryptGroup(security->tkip,p,n,security->receiveFrame,sizeof(security->receiveFrame));
            if(result.micFailure)reportTKIPMICFailure(*security,t);
            n=result.length;
            if(n)++tkipGroupRX;
        }else{
            const auto start=workClockUs();
            n=Ath9k::CCMP::decrypt(security->ccmp,p,n,security->receiveFrame,sizeof(security->receiveFrame));
            ++rxSoftwareCCMPCalls;
            rxSoftwareCCMPUs+=workClockUs()-start;
        }
        if(!n){++rxCryptoDrops;return true;}
        if(security->authorized&&!(p[4]&1U))station.protectedPeerRX(t);
        p=security->receiveFrame;
    }
    const uint8_t *body=p;
    if(!tkipGroup)n=fragments.accept(p,n,encrypted,security?security->ccmp.lastVerifiedPN:0,t,body,owner._resetGeneration);
    if(!n)return true;
    if(n>=26&&(body[0]&0x80U)&&(body[24]&0x80U)){
        if(!station.htActive||!authorizedLink||
           (security&&(!encrypted||!security->authorized||security->pairRekey)))return true;
        const unsigned tid=body[24]&15U;
        const uint16_t seq=Station::le16(body+22)>>4;
        if((body[1]&8U)&&station.sequenceSeen[tid]&&station.lastSequence[tid]==seq)return true;
        // Reordering can release a buffered MPDU while rfFrame still
        // holds the current descriptor. Keep both workspaces intact.
        if(n>sizeof(amsduFrame))return true;
        memcpy(amsduFrame,body,n);
        if(Ath9k::RXData::amsdu(amsduFrame,n,board.mac,station.config.bssid,ethernet,this,
            [](void *ctx,const uint8_t *data,size_t size){static_cast<Ath9kFamilyStation *>(ctx)->deliverEthernet(data,size);})&&running){
            station.sequenceSeen[tid]=true;station.lastSequence[tid]=seq;
            if(rate)linkRXRateKbps=rate;
        }
        return true;
    }
    const auto count=station.decapsulate(body,n,ethernet,sizeof(ethernet));
    if(!count)return true;
    const bool key=ethernet[12]==0x88&&ethernet[13]==0x8e;
    if(key){
        if(station.config.externalMLME){
            if(background.phase!=Visit::None)background.cancel=true;
            externalEvent(Ath9kEventEAPOL,ethernet+14,count-14);
            return true;
        }
        return !security||eapol(ethernet,count,t);
    }
    if(!authorizedLink||(security&&(!encrypted||!security->authorized||security->pairRekey)))return true;
    if(rate)linkRXRateKbps=rate;
    deliverEthernet(ethernet,count);
    return true;
}

inline void Ath9kFamilyStation::serviceBATimers(uint64_t t)
{
    if(!blockAckReady()||csaQuiet||retune||backgroundBlocksData())return;
    for(unsigned tid=0;tid<16;++tid){
        const auto bit=uint16_t(1U<<tid);
        (void)blockAck.waiting(t,tid);
        const auto expired=blockAck.expire(t,tid);
        if(expired&1U)pendingTXDelete|=bit;
        if(expired&2U){
            reorder.stop(tid);rxBATIDs&=uint16_t(~bit);
            pendingRXDelete|=bit;++rxAgedBA;
        }
        for(unsigned direction=0;direction<2;++direction){
            auto &mask=direction?pendingRXDelete:pendingTXDelete;
            if(!(mask&bit)||txCount>=kPendingLimit)continue;
            const auto header=station.header(frame,sizeof(frame),0xd0);
            Ath9k::BlockAck::State::deletion(frame+header,tid,!direction);
            if(queueFrame(frame,header+6,true))mask&=uint16_t(~bit);
        }
    }
}

inline bool Ath9kFamilyStation::serviceRXBlockAck(uint64_t t,uint64_t deadlineUs)
{
    serviceBATimers(t);
    if(!rxBATIDs||!blockAckReady())return true;
    for(unsigned checked=0;checked<Ath9k::RXReorder::kTIDs;++checked){
        const auto tid=rxReorderCursor;
        rxReorderCursor=(tid+1)%Ath9k::RXReorder::kTIDs;
        if(!(rxBATIDs&(1U<<tid)))continue;
        reorder.expireTID(tid,t,this,nullptr);
        if(rxDeliveryFailed||!running)break;
        if(deadlineUs&&workClockUs()>=deadlineUs){
            if(checked+1<Ath9k::RXReorder::kTIDs)rxContinuationPending=true;
            break;
        }
    }
    if(rxDeliveryFailed||!running)return !rxDeliveryFailed;
    return true;
}
