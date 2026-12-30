namespace {
bool externalLocalManagement(const uint8_t *p,size_t n,const uint8_t *station,const uint8_t *peer)
{
    return n>=24&&n<=1024&&!(p[0]&15U)&&!(p[1]&0xc7U)&&!(p[22]&15U)&&
        Station::equal(p+4,peer,6)&&Station::equal(p+10,station,6)&&Station::equal(p+16,peer,6);
}
}

uint32_t Ath9kFamilyStation::capabilities()const
{
    return basicCapabilities|Ath9kCapFTOverDS|Ath9kCapActiveVisits|(powerSupported()?uint32_t(Ath9kCapPowerSave):0U)|((board.ht||board.ht5GHz)?uint32_t(Ath9kCapHT20):0U)|
        ((board.ht40||board.ht40_5GHz)?uint32_t(Ath9kCapHT40):0U)|
        (board.band5GHz?uint32_t(Ath9kCap5GHz):0U)|
        Ath9kCapExternalSecurity|Ath9kCapBackgroundScan|
        (board.ccmpTX?uint32_t(Ath9kCapHardwareCCMP):0U)|
        (board.ccmpRX?uint32_t(Ath9kCapHardwareRXCCMP):0U)|
        (txAMSDUSupported()&&(board.ht||board.ht5GHz)?uint32_t(Ath9kCapTXAMSDU):0U);
}

void Ath9kFamilyStation::externalSnapshot(Ath9kAdvancedReply &out)const
{
    bzero(&out,sizeof(out));
    out.version=ATH9K_ADVANCED_ABI;out.size=sizeof(out);out.generation=owner._resetGeneration;
    out.capabilities=capabilities();
    // The profile is global. Per-band widths remain in Ath9kChannelPlan.
    // AR2427 and legacy-only EEPROMs have no HT profile to advertise.
    if(out.capabilities&Ath9kCapHT20){
        auto ht=Ath9kHTRadioProfile(board.rxChains,board.txChains,board.shortGI20,board.enhanced,
            largeReceiveWindow(),board.rxLDPC,board.rxSTBC);
        ht.shortGI40=(out.capabilities&Ath9kCapHT40)!=0;
        out.capabilities|=Ath9kHTProfileBits(ht);
    }
    out.phase=phase;out.linkUp=authorizedLink;
    out.rssi=peerRSSI;
    out.channel=background.phase==Visit::None?channel:background.home;
    out.secondary=station.config.secondary;
    out.rxChannelMask=uint32_t(rxMask&ATH9K_CHANNEL_MASK_2GHZ);
    out.txChannelMask=uint32_t(txMask&ATH9K_CHANNEL_MASK_2GHZ);
    memcpy(out.mac,board.mac,6);memcpy(out.country,country,2);
    memcpy(out.bssid,profile.bssid,6);memcpy(out.ssid,profile.ssid,profile.ssidLength);
    out.ssidLength=profile.ssidLength;
    if(external){
        out.token=external->token;out.association=external->association;
        out.security=external->security;out.eventSerial=external->eventSerial;
    }
}

void Ath9kFamilyStation::externalEvent(unsigned type,const uint8_t *data,size_t length,int rssi,
                                      uint32_t flags,uint64_t cookie)
{
    auto *s=external;
    if(!s||!s->owner||length>ATH9K_ADVANCED_FRAME||(!data&&length))return;
    if(type==Ath9kEventBSS&&length>=24&&data[0]==0x80){
        for(unsigned i=0;i<s->count;++i){
            const auto &queued=s->events[(s->head+i)%s->capacity];
            if(queued.eventType==type&&queued.dataLength>=24&&queued.generation==owner._resetGeneration&&
               Station::equal(queued.data+16,data+16,6))return;
        }
    }
    if(s->count==s->capacity){
        if(type==Ath9kEventBSS){++s->droppedBSS;return;}
        s->clearEvents();s->clearM4();s->fatal=true;
        if(security&&security->external)security->forget();
        txCount=0;link(false);
        type=Ath9kEventOverflow;data=nullptr;length=flags=cookie=0;
        ++s->overflows;
    }
    auto &event=s->events[(s->head+s->count)%s->capacity];
    externalSnapshot(event);
    event.eventType=type;event.rssi=rssi;event.eventFlags=flags;event.cookie=cookie;
    event.eventSerial=++s->eventSerial;event.dataLength=uint32_t(length);
    if(length)memcpy(event.data,data,length);
    ++s->count;
}

void Ath9kFamilyStation::externalScanDone(Ath9kScanResult result)
{
    auto *s=external;
    if(s&&s->scanState==Ath9kAdvancedState::ScanRunning){
        s->scanState=Ath9kAdvancedState::ScanFinished;
        s->scanResult=result;
        if(s->count<s->capacity){
            externalEvent(Ath9kEventScanDone,nullptr,0,0,result,s->scanCookie);
            s->scanState=Ath9kAdvancedState::ScanQueued;
        }
    }
}

void Ath9kFamilyStation::externalClose(uint16_t reason,const char *source,const uint8_t *p,size_t n)
{
    auto *s=external;
    if(!s||!s->active)return;
    roamHolding=false;
    s->active=s->readyPending=s->authorizeRequested=s->associatedNotified=false;
    s->clearM4();
    owner.setProperty("Ath9kExternalLastDisconnectSource",source);
    owner.setProperty("Ath9kExternalLastDisconnectReason",reason,16);
    externalEvent(Ath9kEventDisconnected,p,n,0,reason);
    if(security&&security->external)security->forget();
    station.disable();fragments.reset();clearRXBlockAck();txCount=0;link(false);
}

bool Ath9kFamilyStation::externalReadyForData()const
{
    const auto *s=external;
    if(!s||!s->active||!s->associatedNotified||!s->authorizeRequested)return false;
    if(!s->security)return true;
    return security&&security->authorized&&security->ccmp.pairwise.installed&&
        (!(s->flags&Ath9kAdvPMF)||security->pmf.keys[0].installed||security->pmf.keys[1].installed);
}

bool Ath9kFamilyStation::serviceExternal(uint64_t t)
{
    auto *s=external;
    if(!s||!s->active||!station.config.externalMLME)return true;
    if(s->fatal||(!s->readyPending&&station.phase==Station::Phase::Disabled))return false;
    if(s->associatedNotified&&station.phase==Station::Phase::Backoff){
        externalClose(station.reason,"external-peer-loss");
        finishIdle();
        return true;
    }
    if(security&&security->external)
        security->authorized=s->authorizeRequested&&s->m4Acknowledged&&security->ccmp.pairwise.installed&&
            (!(s->flags&Ath9kAdvPMF)||security->pmf.keys[0].installed||security->pmf.keys[1].installed);
    if(!s->readyPending||!station.rateCount)return true;

    if(s->flags&Ath9kAdvFTOverDS){
        station.phase=Station::Phase::Authenticating;station.deadline=t+kConnectMs;
        s->readyPending=false;
        externalEvent(Ath9kEventReady,nullptr,0,0,0,s->authCookie);
        return !s->fatal;
    }
    Station::put16(s->authFrame+22,uint16_t((station.sequence++&4095U)<<4));
    if(!queueFrame(s->authFrame,s->authLength,true))return true;
    auto &notice=queuedTX(txCount-1);
    notice.externalKind=ExternalAuth;notice.externalCookie=s->authCookie;
    station.phase=Station::Phase::Authenticating;station.deadline=t+kConnectMs;
    s->readyPending=false;
    ++s->authFramesQueued;
    externalEvent(Ath9kEventReady,nullptr,0,0,0,s->authCookie);
    return !s->fatal;
}

bool Ath9kFamilyStation::externalTXComplete(uint8_t ac,unsigned slot,const ActiveTX &active,bool ack)
{
    auto *s=external;
    if(!s||!s->active)return true;
    if(active.externalKind==ExternalM4){
        if(ack&&active.externalCookie==s->m4Cookie)s->m4Acknowledged=true;
        return true;
    }
    const size_t offset=kTXBuffer+(unsigned(ac)*kTXDescriptorsPerQueue+slot)*kBufferBytes;
    if(active.length>sizeof(frame)||dma->readBytes(offset,frame,active.length)!=active.length)return false;
    OSSynchronizeIO();
    externalEvent(Ath9kEventTXStatus,frame,active.length,0,ack?1:0,active.externalCookie);
    return !s->fatal;
}

bool Ath9kFamilyStation::externalManagement(const uint8_t *p,size_t n,uint64_t t,
                                          const Ath9k::RXReorder::CryptoTag &tag)
{
    auto *s=external;
    if(!s||!s->active||n<24)return false;
    const unsigned subtype=p[0];
    if(subtype!=0xb0&&subtype!=0x10&&subtype!=0x30&&subtype!=0xd0&&subtype!=0xc0&&subtype!=0xa0)return false;
    if(n>ATH9K_ADVANCED_FRAME||(p[1]&0x07U)||(p[22]&15U)||!Station::equal(p+10,station.config.bssid,6)||
       !Station::equal(p+16,station.config.bssid,6)||(!(p[4]&1U)&&!Station::equal(p+4,board.mac,6)))return true;
    bool verifiedAction=false;
    if(security&&security->pmf.negotiated&&security->ccmp.pairwise.installed&&Ath9k::PMF::robust(p,n)){
        auto *decoded=security->receiveFrame;
        size_t size=0;
        if(p[4]&1U)size=Ath9k::PMF::verifyGroup(security->pmf,p,n,decoded,sizeof(security->receiveFrame));
        else if(tag.decrypted){
            if(matchingHardwareRXKey(tag))size=Ath9k::PMF::decryptHardware(security->ccmp,p,n,decoded,
                sizeof(security->receiveFrame),tag.index,tag.epoch,hwRXEpoch);
            if(size)++hwRXFrames;else ++hwRXRejected;
        }else if(p[1]&0x40U)size=Ath9k::PMF::decrypt(security->ccmp,p,n,decoded,sizeof(security->receiveFrame));
        else{
            ++security->pmf.unprotected;
            if(subtype==0xc0||subtype==0xa0)externalEvent(Ath9kEventManagement,p,n,0,1);
            return true;
        }
        if(!size)return true;
        p=decoded;n=size;verifiedAction=true;
    }else if(p[1]&0x40U)return true;

    if(dfs.home&&subtype==0xd0&&n>=26&&((p[24]==0&&p[25]==4)||(p[24]==4&&p[25]==4))){
        dfs.vacate(channel,t,"family-dfs-switch-action",true);
        return true;
    }
    if(subtype==0xb0){
        if(station.phase==Station::Phase::Authenticating&&n>=30&&Station::le16(p+24)==s->authAlgorithm){
            s->lastAuthStatus=Station::le16(p+28);++s->authResponses;
            externalEvent(Ath9kEventManagement,p,n);
        }
    }else if(subtype==0x10||subtype==0x30){
        if(station.phase!=Station::Phase::Associating||n<30||
           !s->associationIELength||s->assocComebackAt||subtype!=(s->associationIEs[0]|0x10U))return true;
        ++s->associationResponses;s->lastAssociationStatus=Station::le16(p+26);
        uint32_t comebackTU=0;
        if(s->lastAssociationStatus==30&&Ath9kAssociationComebackInterval(p+30,n-30,comebackTU)){
            const uint64_t retryAt=t+uint64_t(comebackTU)*1024U/1000U;
            // Match the SME's TU timer. Bound the entire extension, including
            // a second status 30 after a fresh cookie, to one window per join.
            constexpr uint64_t maximumWait=60000ULL*1024U/1000U;
            constexpr uint64_t grace=5000;
            if(!s->assocComebackLimit)s->assocComebackLimit=t+maximumWait+grace;
            if(retryAt>s->assocComebackLimit-grace){
                externalClose(4,"family-comeback-limit",nullptr,0);
                finishIdle();return true;
            }
            s->assocComebackAt=retryAt?retryAt:1;
            if(operationDeadline&&operationDeadline<retryAt+grace)operationDeadline=retryAt+grace;
            station.status=30;txCount=0;
            externalEvent(Ath9kEventManagement,p,n);
            return true;
        }
        if(station.managementFrame(p,n,t)){
            s->associatedNotified=true;
            externalEvent(Ath9kEventAssociated,p,n);
        }else if(s->lastAssociationStatus)externalEvent(Ath9kEventManagement,p,n);
    }else if(subtype==0xc0||subtype==0xa0){
        if(n>=26){
            externalClose(Station::le16(p+24),"external-ap-disconnect",p,n);
            finishIdle();
        }
    }else if(subtype==0xd0&&switchAction(p,n,t,verifiedAction)){
        return true;
    }else if(subtype==0xd0&&peerHTAction(p,n)){
        // The frame has already passed the external PMF checks above.
        return true;
    }else if(subtype==0xd0&&n>=26&&p[24]==3){
        if(!receiveBlockAckAction(p,n,t))s->fatal=true;
    }else externalEvent(Ath9kEventManagement,p,n);
    return true;
}

IOReturn Ath9kFamilyStation::advancedRequest(const Ath9kAdvancedRequest *input,Ath9kAdvancedReply *output,void *client)
{
    auto *s=external;
    if(!input){
        if(s&&s->owner==client){
            s->owner=nullptr;s->clearEvents();
            if(s->active||s->scanState==Ath9kAdvancedState::ScanRunning)disconnect();
            s->active=false;s->scanState=Ath9kAdvancedState::ScanIdle;
        }
        return kIOReturnSuccess;
    }
    if(owner._serviceStopping)return kIOReturnNotAttached;
    if(!output||!client)return kIOReturnBadArgument;
    const auto &q=*input;
    const bool scan5GHz=q.operation==Ath9kAdvScan&&(q.flags&Ath9kAdvScanInclude5GHz);
    const uint64_t requestedScan=uint64_t(q.scanChannelMaskHigh)<<32|q.scanChannelMask;
    if(q.version!=ATH9K_ADVANCED_ABI||q.size!=sizeof(q)||q.operation>Ath9kAdvCancelScan||
       q.dataLength>ATH9K_ADVANCED_FRAME||q.ssidLength>32||q.sequenceLength>6||
       (requestedScan&&(q.operation!=Ath9kAdvScan||
         (scan5GHz?requestedScan>>(Ath9kChannels2GHz+Ath9kChannels5GHz):requestedScan&~ATH9K_CHANNEL_MASK_2GHZ))))
        return kIOReturnBadArgument;
    if(q.operation==Ath9kAdvQuery){externalSnapshot(*output);return kIOReturnSuccess;}
    if(retryDue&&(q.operation==Ath9kAdvAcquire||q.operation==Ath9kAdvAuthenticate||q.operation==Ath9kAdvAssociate||q.operation==Ath9kAdvScan))
        return kIOReturnBusy;
    if(q.operation==Ath9kAdvAcquire){
        if(s&&s->owner&&s->owner!=client)return kIOReturnBusy;
        if(q.country[0]||q.country[1]){
            const char selected[]={q.country[0],q.country[1],0};
            if(!Regulatory::country(selected))return kIOReturnBadArgument;
            if(running&&memcmp(selected,country,2))return kIOReturnBusy;
            if(memcmp(country,selected,2))cache.clear();
            memcpy(country,selected,3);refreshMasks();
        }
        if(!s){s=new Ath9kAdvancedState;if(!s)return kIOReturnNoMemory;external=s;}
        if(!s->owner){
            if(nextExternalToken==UINT32_MAX)return kIOReturnNoResources;
            s->owner=client;s->token=++nextExternalToken;s->fatal=false;s->clearEvents();
        }
        externalSnapshot(*output);return kIOReturnSuccess;
    }
    if(!s||s->owner!=client||!q.token||q.token!=s->token)return kIOReturnNotPrivileged;
    if(q.operation==Ath9kAdvEvent){
        if(s->scanState==Ath9kAdvancedState::ScanFinished&&s->count<s->capacity){
            externalEvent(Ath9kEventScanDone,nullptr,0,0,s->scanResult,s->scanCookie);
            s->scanState=Ath9kAdvancedState::ScanQueued;
        }
        if(!s->count){externalSnapshot(*output);return kIOReturnSuccess;}
        *output=s->events[s->head];s->head=(s->head+1)%s->capacity;--s->count;
        if(output->eventType==Ath9kEventScanDone)s->scanState=Ath9kAdvancedState::ScanIdle;
        return kIOReturnSuccess;
    }
    if(q.operation==Ath9kAdvRelease){
        (void)advancedRequest(nullptr,nullptr,client);
        externalSnapshot(*output);return kIOReturnSuccess;
    }
    if(q.operation==Ath9kAdvDisconnect){
        if(q.dataLength!=0&&q.dataLength!=2)return kIOReturnBadArgument;
        if(q.dataLength&&(q.association!=s->association||q.generation!=owner._resetGeneration))return kIOReturnNotReady;
        const uint16_t reason=q.dataLength?Station::le16(q.data):kDataReason;
        if(!reason)return kIOReturnBadArgument;
        disconnect(reason);
        externalSnapshot(*output);return kIOReturnSuccess;
    }
    if(q.operation==Ath9kAdvCancelScan){
        if(s->scanState==Ath9kAdvancedState::ScanRunning&&(!q.cookie||q.cookie==s->scanCookie)){
            if(scan)finishIdle();
            else if(background.phase!=Visit::None)background.cancel=true;
        }
        externalSnapshot(*output);return kIOReturnSuccess;
    }
    if(!owner._devicePowerOn||quarantined||leaving||owner._recoveryUncertain)return kIOReturnNotReady;
    if(q.generation&&q.generation!=owner._resetGeneration)return kIOReturnNotReady;

    if(q.operation==Ath9kAdvScan){
        if(q.flags&~uint32_t(Ath9kAdvActiveScan|Ath9kAdvBackground|Ath9kAdvScanInclude5GHz))return kIOReturnBadArgument;
        if(s->scanState!=Ath9kAdvancedState::ScanIdle)return kIOReturnBusy;
        uint64_t selected=scan5GHz?rxMask:rxMask&ATH9K_CHANNEL_MASK_2GHZ;
        if(requestedScan)selected&=requestedScan;
        if(!selected)return kIOReturnNotPermitted;
        Ath9kControlRequest command={};
        command.version=ATH9K_CONTROL_ABI;command.size=sizeof(command);
        if(authorizedLink){
            command.flags=Ath9kScanBackground|(q.flags&Ath9kAdvActiveScan?Ath9kScanActive:0);
            if(q.ssidLength>sizeof(command.ssid))return kIOReturnBadArgument;
            command.ssidLength=q.ssidLength;memcpy(command.ssid,q.ssid,q.ssidLength);
            const auto result=startBackground(command,selected);
            if(result!=kIOReturnSuccess)return result;
        }else{
            if(s->active)return kIOReturnBusy;
            command.flags=(q.flags&Ath9kAdvActiveScan?Ath9kScanActive:0)|(scan5GHz?Ath9kScanInclude5GHz:0);
            command.ssidLength=q.ssidLength;memcpy(command.ssid,q.ssid,q.ssidLength);
            auto *reply=static_cast<Ath9kControlReply *>(IOMalloc(sizeof(Ath9kControlReply)));
            if(!reply)return kIOReturnNoMemory;
            const auto result=request(Ath9kScan,command,*reply);
            IOFree(reply,sizeof(*reply));
            if(result!=kIOReturnSuccess)return result;
            scanRequestedMask=scanRemaining=selected;
        }
        s->fatal=false;s->scanCookie=q.cookie;s->scanState=Ath9kAdvancedState::ScanRunning;
        externalSnapshot(*output);return kIOReturnSuccess;
    }
    if(background.phase!=Visit::None){
        background.cancel=true;
        return kIOReturnBusy;
    }
    if(q.operation==Ath9kAdvAuthenticate){
        if(!(q.flags&Ath9kAdvContinue)&&cache.provisional(q.bssid,now()))return kIOReturnNotReady;
        if(((q.flags&Ath9kAdvPowerSave)&&!powerSupported())||((q.flags&Ath9kAdvHT)&&!supportsHT(q.channel))||
           ((q.flags&Ath9kAdvTXAMSDU)&&(!(q.flags&Ath9kAdvHT)||!supportsHT(q.channel)))||
           ((q.flags&Ath9kAdvRXCCMP)&&(!board.ccmpRX||q.security==Ath9kSecurityOpen))||
           q.secondary<-1||q.secondary>1||(q.secondary&&(!(q.flags&Ath9kAdvHT)||!supportsHT40(q.channel))))
            return kIOReturnUnsupported;
        if(!q.ssidLength||!Station::unicast(q.bssid)||!Ath9kChannelBit(q.channel)||q.dataLength<30||
           q.data[0]!=0xb0||!externalLocalManagement(q.data,q.dataLength,board.mac,q.bssid)||
           (q.security!=Ath9kSecurityOpen&&q.security!=Ath9kSecurityPSK&&q.security!=Ath9kSecuritySAE&&q.security!=Ath9kSecurityEAP))
            return kIOReturnBadArgument;
        const unsigned algorithm=Station::le16(q.data+24);
        const bool cached=q.flags&Ath9kAdvPMKSACached;
        const bool ft=q.flags&Ath9kAdvFT;
        if((q.flags&Ath9kAdvFTOverDS)&&(!ft||(q.flags&Ath9kAdvContinue)||!authorizedLink||
           !s->active||!s->associatedNotified||s->security!=q.security||s->association!=q.association||
           q.generation!=owner._resetGeneration||q.dataLength!=30||profile.ssidLength!=q.ssidLength||
           memcmp(profile.ssid,q.ssid,q.ssidLength)||!memcmp(profile.bssid,q.bssid,6)))return kIOReturnNotPermitted;
        if((ft&&(!q.security||cached))||(cached&&q.security!=Ath9kSecuritySAE)||
           algorithm!=(ft?2U:q.security==Ath9kSecuritySAE&&!cached?3U:0U))
            return kIOReturnNotPermitted;
        if(q.flags&Ath9kAdvContinue){
            if(!s->active||q.association!=s->association||q.security!=s->security||
               q.channel!=profile.channel||q.secondary!=requestedSecondary(profile.flags)||
               q.powerLimitTwiceDb!=requestedStationPower||q.ssidLength!=profile.ssidLength||
               memcmp(q.bssid,profile.bssid,6)||memcmp(q.ssid,profile.ssid,q.ssidLength)||
               q.cookie<s->authCookie||s->authAlgorithm!=algorithm||
               (station.phase!=Station::Phase::Authenticating&&!s->readyPending))return kIOReturnNotReady;
        }else{
            if(scan||retune||csaPending||Station::le16(q.data+26)!=1)return kIOReturnBusy;
            const Ath9k::ChannelSpec spec{uint8_t(q.channel),int8_t(q.secondary)};
            if(Ath9kChannelIsDFS(q.channel)&&(q.flags&(Ath9kAdvPowerSave|Ath9kAdvFT|Ath9kAdvRXCCMP)))return kIOReturnUnsupported;
            if(joinPermission(country,spec,q.powerLimitTwiceDb,q.bssid,q.ssid,q.ssidLength).result!=Regulatory::Result::Ready)
                return kIOReturnNotPermitted;
            if(s->association==UINT32_MAX)return kIOReturnNoResources;
            if(s->active&&s->security==q.security&&profile.ssidLength==q.ssidLength&&
               !memcmp(profile.ssid,q.ssid,q.ssidLength)){
                beginRoamHold(now());
                if(roamHolding)++roamCount;
            }
            s->clearEvents();s->clearM4();++s->association;
            s->authorizeRequested=s->associatedNotified=s->fatal=false;
            s->associationIELength=0;s->assocComebackAt=s->assocComebackLimit=0;s->security=q.security;s->flags=q.flags;
            if(q.security==Ath9kSecuritySAE)s->flags|=Ath9kAdvPMF;
            s->active=true;
            AthSecurity::wipe(&profile,sizeof(profile));
            profile.version=ATH9K_CONTROL_ABI;profile.size=sizeof(profile);
            requestedStationPower=q.powerLimitTwiceDb;powerSources=0;
            profile.channel=q.channel;profile.powerLimitTwiceDb=q.powerLimitTwiceDb;
            profile.ssidLength=q.ssidLength;memcpy(profile.ssid,q.ssid,q.ssidLength);
            memcpy(profile.bssid,q.bssid,6);memcpy(profile.country,country,2);
            profile.security=q.security?Ath9kWPA2PSK:Ath9kOpen;
            profile.flags=(q.flags&Ath9kAdvPowerSave?Ath9kPowerSave:0)|(q.flags&Ath9kAdvHT?Ath9kHT20:0)|
                (q.secondary>0?Ath9kHT40Plus:q.secondary<0?Ath9kHT40Minus:0)|
                (q.flags&Ath9kAdvHWCCMP?Ath9kHardwareCCMP:0)|
                (q.flags&Ath9kAdvTXAMSDU?Ath9kTXAMSDU:0);
            retune=true;forceHT20=false;phase=Ath9kPreparing;
            operationDeadline=now()+kInitialCalMs+kConnectMs;
            link(false);
        }
        memcpy(s->authFrame,q.data,q.dataLength);s->authLength=q.dataLength;
        s->authAlgorithm=algorithm;s->authCookie=q.cookie;s->readyPending=true;
        ++s->authRequests;
    }else{
        if(!s->active||q.association!=s->association||!running||!stationReady()||!acking||!configured||
           !station.config.externalMLME||retune)return kIOReturnNotReady;
        if(q.operation==Ath9kAdvAssociate){
            const bool continued=q.flags&Ath9kAdvContinue;
            if(s->assocComebackAt&&(continued||q.cookie<=s->assocCookie||
               q.generation!=owner._resetGeneration||now()<s->assocComebackAt))return kIOReturnNotReady;
            if((continued&&station.phase!=Station::Phase::Associating)||
               (!continued&&station.phase!=Station::Phase::Authenticating&&station.phase!=Station::Phase::Associating))
                return kIOReturnNotReady;
            if(q.dataLength<(q.data[0]==0x20?34U:28U)||(q.data[0]!=0&&q.data[0]!=0x20)||
               !externalLocalManagement(q.data,q.dataLength,board.mac,profile.bssid))return kIOReturnBadArgument;
            if((s->flags&Ath9kAdvFT)&&q.data[0]!=0x20)return kIOReturnNotPermitted;
            if(continued&&(q.cookie!=s->assocCookie||q.dataLength!=s->associationIELength||
                          memcmp(q.data,s->associationIEs,q.dataLength)))return kIOReturnNotReady;
            if(s->security==Ath9kSecuritySAE&&!(q.flags&Ath9kAdvPMF))return kIOReturnNotPermitted;
            if(!Station::validAssociationHT(station.config,q.data,q.dataLength))return kIOReturnUnsupported;
            if(!queueFrame(q.data,q.dataLength,true))return kIOReturnNoResources;
            s->assocComebackAt=0;
            s->flags=(s->flags&~uint32_t(Ath9kAdvPMF))|(q.flags&Ath9kAdvPMF);
            if(security)security->pmf.negotiated=bool(s->flags&Ath9kAdvPMF);
            memcpy(s->associationIEs,q.data,q.dataLength);
            s->associationIELength=q.dataLength;s->assocCookie=q.cookie;
            station.phase=Station::Phase::Associating;
        }else if(q.operation==Ath9kAdvEAPOL){
            if(q.dataLength<4||q.dataLength>1500||station.phase!=Station::Phase::Associated)return kIOReturnBadArgument;
            uint8_t *wired=amsduFrame;
            memcpy(wired,profile.bssid,6);memcpy(wired+6,board.mac,6);wired[12]=0x88;wired[13]=0x8e;
            memcpy(wired+14,q.data,q.dataLength);
            auto n=station.encapsulate(wired,q.dataLength+14,frame,sizeof(frame));
            const uint8_t *packet=frame;
            if(q.flags&Ath9kAdvEncrypted){
                if(!security)return kIOReturnNotReady;
                n=Ath9k::CCMP::encrypt(security->ccmp,frame,n,security->transmitFrame,sizeof(security->transmitFrame));
                packet=security->transmitFrame;
            }
            const unsigned response=Ath9kPairwiseResponse(q.data,q.dataLength);
            if(response==4&&(!q.cookie||n>sizeof(s->m4Frame)))return kIOReturnBadArgument;
            if(!queueFrame(packet,n,false,false,true))return kIOReturnNoResources;
            if(response)s->clearM4();
            if(response==4){
                s->m4Cookie=q.cookie;s->m4AwaitingPTK=true;s->m4Length=unsigned(n);
                memcpy(s->m4Frame,packet,n);
                auto &tx=queuedTX(txCount-1);
                tx.externalKind=ExternalM4;tx.externalCookie=q.cookie;
            }
        }else if(q.operation==Ath9kAdvKey){
            if(!security||!s->associatedNotified||q.algorithm>Ath9kKeyBIPCMAC128||
               q.dataLength!=q.sequenceLength+(q.algorithm==Ath9kKeyNone?0U:16U))return kIOReturnBadArgument;
            const bool pairwise=q.flags&Ath9kAdvPairwise;
            if(pairwise&&(q.keyIndex||q.algorithm==Ath9kKeyBIPCMAC128||
               (q.algorithm==Ath9kKeyCCMP&&!Station::equal(q.bssid,profile.bssid,6))))
                return kIOReturnBadArgument;
            if(q.keyIndex>5||(q.algorithm==Ath9kKeyCCMP&&q.keyIndex>3))return kIOReturnBadArgument;
            uint64_t sequence=0;
            for(unsigned i=0;i<q.sequenceLength;++i)sequence|=uint64_t(q.data[i])<<(8*i);
            if(q.algorithm==Ath9kKeyBIPCMAC128){
                if(!security->pmf.install(q.keyIndex,q.data+q.sequenceLength,16,sequence))return kIOReturnBadArgument;
            }else if(q.keyIndex>=4){
                AthSecurity::wipe(&security->pmf.keys[q.keyIndex-4],sizeof(Ath9k::PMF::GroupKey));
            }else{
                auto &key=pairwise?security->ccmp.pairwise:security->ccmp.group[q.keyIndex];
                const bool changed=q.algorithm==Ath9kKeyNone?key.installed:key.install(q.data+q.sequenceLength,sequence);
                if(q.algorithm==Ath9kKeyNone)key.clear();
                if(changed){
                    fragments.reset();reorder.dropPending();
                    if(pairwise){
                        security->ccmp.txPN=0;security->authorized=false;
                        link(false);txCount=0;
                        if(q.algorithm==Ath9kKeyNone||!q.cookie||q.cookie!=s->m4Cookie||!s->m4AwaitingPTK)s->clearM4();
                        if(s->m4Cookie&&!s->m4Acknowledged&&s->m4Length){
                            const auto &current=txQueues[Ath9k::WMM::BE];
                            const bool active=txControlActive&&current.slots[current.head].externalKind==ExternalM4&&
                                current.slots[current.head].externalCookie==s->m4Cookie;
                            if(!active){
                                if(!queueFrame(s->m4Frame,s->m4Length,false,false,true))return kIOReturnNoResources;
                                auto &tx=queuedTX(txCount-1);
                                tx.externalKind=ExternalM4;tx.externalCookie=s->m4Cookie;
                            }
                        }
                    }
                }
                if(pairwise)s->m4AwaitingPTK=false;
            }
        }else if(q.operation==Ath9kAdvPort){
            if(q.flags&~uint32_t(1U|Ath9kAdvFT))return kIOReturnUnsupported;
            if(q.flags&Ath9kAdvFT){
                if(!(q.flags&1U)||!(s->flags&Ath9kAdvFT)||!s->associatedNotified||
                   q.generation!=owner._resetGeneration)return kIOReturnNotPermitted;
                if(!security||!security->ccmp.pairwise.installed||
                   ((s->flags&Ath9kAdvPMF)&&!security->pmf.keys[0].installed&&!security->pmf.keys[1].installed))
                    return kIOReturnNotReady;
                s->m4Acknowledged=true;
                s->flags&=~uint32_t(Ath9kAdvFT);
            }
            s->authorizeRequested=bool(q.flags&1U);
            if(!s->authorizeRequested){if(security)security->authorized=false;link(false);}
        }else if(q.operation==Ath9kAdvManagement){
            if(!externalLocalManagement(q.data,q.dataLength,board.mac,profile.bssid)||
               (q.data[0]!=0xd0&&q.data[0]!=0xc0&&q.data[0]!=0xa0))return kIOReturnBadArgument;
            if(security&&security->pmf.negotiated&&Ath9k::PMF::robust(q.data,q.dataLength)&&
               !security->ccmp.pairwise.installed)return kIOReturnNotReady;
            if(!queueFrame(q.data,q.dataLength,true))return kIOReturnNoResources;
        }else return kIOReturnBadArgument;
    }
    if(!delay(1))return kIOReturnError;
    externalSnapshot(*output);return kIOReturnSuccess;
}
