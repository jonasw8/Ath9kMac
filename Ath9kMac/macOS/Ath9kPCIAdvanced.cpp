#include "Ath9kRuntime.hpp"
namespace {
constexpr uint32_t advancedCapabilities=Ath9kCapRegulatoryPower|Ath9kCapRRMActive|Ath9kCapFTOverDS|Ath9kCapHardwareCCMP|Ath9kCapHardwareRXCCMP|Ath9kCapExternalSecurity|Ath9kCapBackgroundScan|Ath9kCapContinuousRoam;
}
void Ath9kPCIDevice::advancedSnapshot(Ath9kAdvancedReply &out){
    auto *d=this;
    const auto *a=d->_advanced;const auto *c=d->_control;const auto *r=d->_passiveRX;
    out.version=ATH9K_ADVANCED_ABI;out.size=sizeof(out);out.generation=d->_resetGeneration;out.capabilities=advancedCapabilities|
        Ath9kRuntime::ht9287Capabilities(d->_boardCalibration.opCapFlags)|
        Ath9kHTProfileBits(Ath9kHTRadioProfile(d->_boardCalibration.rxMask,d->_boardCalibration.txMask,true,false,
        d->getProperty("Ath9kAR9287LargeRX")!=kOSBooleanFalse,false,true));
    if(a){out.token=a->token;out.association=a->association;out.security=a->security;out.eventSerial=a->eventSerial;}
    if(c){out.rxChannelMask=c->rxMask;out.txChannelMask=c->txMask;out.phase=c->phase;out.channel=c->channel;memcpy(out.country,c->country,2);}
    memcpy(out.mac,d->_macAddress,6);
    if(r){out.rssi=Ath9k::RadioDiscovery::signalDbm(r->beaconRSSI);out.linkUp=r->stationLink&&!(c&&c->cancel);
        memcpy(out.bssid,r->station.config.bssid,6);out.ssidLength=r->station.config.ssidLength;
        memcpy(out.ssid,r->station.config.ssid,out.ssidLength);out.secondary=r->station.config.secondary;}
}
namespace {
bool localManagement(const uint8_t *p,size_t n,const uint8_t mac[6],const uint8_t bssid[6]){
    return p&&n>=24&&n<=2048&&!(p[0]&15U)&&!(p[1]&0xc7U)&&(W::le16(p+22)&15U)==0&&
        W::equal(p+10,mac,6)&&W::equal(p+4,bssid,6)&&W::equal(p+16,bssid,6);
}

}
void Ath9kPCIDevice::advancedEvent(unsigned type,const uint8_t *p,size_t n,int rssi,uint32_t flags,uint64_t cookie){
    auto *a=_advanced;if(!a||!a->owner||n>ATH9K_ADVANCED_FRAME||(!p&&n))return;
    if(a->count==a->capacity){
        if(type==Ath9kEventBSS){++a->droppedBSS;return;}
        ++a->overflows;a->clearEvents();a->clearM4();a->fatal=true;
        if(a->background&&a->background->security)a->background->security->forget();
        if(_passiveRX){_passiveRX->txBlocked=true;if(_passiveRX->security)_passiveRX->security->forget();_passiveRX->hardwareKeys.invalidate();}
        type=Ath9kEventOverflow;p=nullptr;n=0;
    }
    auto &event=a->events[(a->head+a->count)%a->capacity];bzero(&event,sizeof(event));advancedSnapshot(event);
    event.eventType=type;event.rssi=rssi;event.eventFlags=flags;event.cookie=cookie;event.dataLength=uint32_t(n);
    event.eventSerial=++a->eventSerial;if(n)memcpy(event.data,p,n);++a->count;
}
void Ath9kPCIDevice::releaseAdvancedClient(void *client){
    if(_iqWorkLoop)(void)_iqWorkLoop->runAction(advancedAction,this,nullptr,nullptr,client);
}
void Ath9kPCIDevice::publishAdvancedScanCompletion(){
    auto *a=_advanced;auto *c=_control;
    if(!a||!a->owner||!c||a->scanState!=Ath9kAdvancedState::ScanFinished||a->count==a->capacity)return;
    // BSS results accepted before completion stay ahead of the terminal event.
    advancedEvent(Ath9kEventScanDone,nullptr,0,0,a->scanResult,a->scanCookie);
    a->scanState=Ath9kAdvancedState::ScanQueued;
    setProperty("Ath9kExternalScanSerial",a->scanSerial,64);
}
IOReturn Ath9kPCIDevice::startAdvancedScan(bool active,const uint8_t *ssid,size_t length,uint16_t channels){
    auto *a=_advanced;auto *c=_control;auto *r=_passiveRX;
    if(!a||!a->owner||!c||!r||_recoveryUncertain||r->retainedForSafety)return kIOReturnNotReady;
    if(channels&&!(channels&c->rxMask))return kIOReturnNotPermitted;
    if(r->stationLink&&a->active&&r->station.config.externalMLME)
        return startBackgroundScan(active,ssid,length,channels)?kIOReturnSuccess:kIOReturnBusy;

    Ath9kControlRequest request={};
    request.version=ATH9K_CONTROL_ABI;request.size=sizeof(request);
    request.flags=active?Ath9kScanActive:0;request.ssidLength=static_cast<uint32_t>(length);
    memcpy(request.ssid,ssid,length);
    auto *scratch=static_cast<Ath9kControlReply *>(IOMalloc(sizeof(Ath9kControlReply)));
    if(!scratch)return kIOReturnNoMemory;
    uint32_t selector=Ath9kScan;
    a->bridgingLegacy=true;
    const auto result=controlAction(this,&selector,&request,scratch,nullptr);
    a->bridgingLegacy=false;
    IOFree(scratch,sizeof(*scratch));
    if(result!=kIOReturnSuccess)return result;
    if(channels){
        c->remainingMask&=channels;
        c->singleChannelScan=c->remainingMask&&!(c->remainingMask&(c->remainingMask-1U));
    }
    // The external SME owns selection after this scan.
    c->restore=c->roaming=c->wakeReconnect=c->profileValid=false;
    AthSecurity::wipe(&c->profile,sizeof(c->profile));
    a->active=a->readyPending=a->associatePending=a->associatedNotified=false;
    a->authorizeRequested=a->m4Acknowledged=a->roamHold=false;
    a->assocComebackAt=0;
    a->clearEvents();
    return kIOReturnSuccess;
}
void Ath9kPCIDevice::resumeAdvancedScan(){
    auto *a=_advanced;
    if(!a||!a->owner||!a->deferredScan.pending)return;
    const auto scan=a->deferredScan;
    a->deferredScan={};
    const auto result=startAdvancedScan(scan.active,scan.ssid,scan.length,scan.channels);
    setProperty("Ath9kExternalDeferredScan",result==kIOReturnSuccess?"started-after-power-on":"rejected-after-power-on");
    if(result!=kIOReturnSuccess&&a->scanState==Ath9kAdvancedState::ScanRunning)
        finishControlScan(Ath9kScanFailed,"wake-scan-start-failed");
}
IOReturn Ath9kPCIDevice::advancedAction(OSObject *owner,void *input,void *output,void *client,void *){
    auto *d=static_cast<Ath9kPCIDevice *>(owner);auto *c=d->_control;auto *r=d->_passiveRX;auto *a=d->_advanced;
    if(d->_familyStation)return d->familyAdvancedRequest(input,output,client);
    if(!input){
        if(a&&a->owner==client){
            a->deferredScan={};
            a->scanState=Ath9kAdvancedState::ScanIdle;
        }
        if(a&&a->owner==client&&c&&!a->active&&
           (c->disconnectTXPending||(c->cancel&&c->forget)||
            (c->phase==Ath9kIdle&&!c->profileValid&&!c->scan&&!c->pending&&!c->waiting))){
            a->owner=nullptr;
            a->clearEvents();
            return kIOReturnSuccess;
        }
        if(a&&a->owner==client){if(a->background&&a->background->security)a->background->security->forget();a->owner=nullptr;a->active=a->roamHold=false;a->clearEvents();a->clearM4();
            a->assocComebackAt=0;
            if(c){AthSecurity::wipe(&c->profile,sizeof(c->profile));c->profileValid=false;c->cancel=c->forget=true;c->wakeReconnect=false;}
            if(r){r->station.disable();r->stationRequested=false;if(r->security)r->security->forget();
        r->hardwareKeys.invalidate();}
            if(!d->_serviceStopping&&!d->_systemSleeping&&d->_devicePowerOn)(void)d->armControlTimer(1);}
        return kIOReturnSuccess;
    }
    if(d->_serviceStopping)return kIOReturnNotAttached;
    if(!c||!r||!output||!client)return kIOReturnNotReady;
    const auto &q=*static_cast<Ath9kAdvancedRequest *>(input);auto &reply=*static_cast<Ath9kAdvancedReply *>(output);
    if(q.version!=ATH9K_ADVANCED_ABI||q.size!=sizeof(q)||q.operation>Ath9kAdvCancelScan||q.scanChannelMaskHigh||
       (q.scanChannelMask&&(q.operation!=Ath9kAdvScan||(q.scanChannelMask&~0x1fffU)))||
       q.dataLength>ATH9K_ADVANCED_FRAME||q.ssidLength>32||q.sequenceLength>6)return kIOReturnBadArgument;
    if(q.operation==Ath9kAdvQuery){if(!c->channelsPrepared)d->refreshControlChannels(20);d->advancedSnapshot(reply);return kIOReturnSuccess;}
    if(q.operation==Ath9kAdvAcquire){
        if(c->disconnectTXPending)return kIOReturnBusy;
        if(q.country[0]||q.country[1]){const char country[]={q.country[0],q.country[1],0};
            if(!Ath9k::Regulatory::country(country))return kIOReturnBadArgument;
            if((c->profileValid||(a&&a->scanState==Ath9kAdvancedState::ScanRunning))&&
               memcmp(c->country,country,2))return kIOReturnBusy;}
        if(!a){a=new Ath9kAdvancedState;if(!a)return kIOReturnNoMemory;d->_advanced=a;}
        if(a->owner&&a->owner!=client)return kIOReturnBusy;
        if(!a->owner){if(a->nextToken==UINT32_MAX)return kIOReturnNoResources;
            a->token=++a->nextToken;a->owner=client;a->scanSerial=c->scanSerial;
            d->removeProperty("Ath9kExternalLastAuthPreparationFailure");}
        if(q.country[0]&&q.country[1]){const char country[]={q.country[0],q.country[1],0};
            if(memcmp(c->country,country,2))c->cache.clear();
            memcpy(c->country,country,3);d->setProperty("Ath9kStationCountry",country);}
        d->refreshControlChannels(20);d->advancedSnapshot(reply);return kIOReturnSuccess;
    }
    if(!a||a->owner!=client||!q.token||q.token!=a->token)return kIOReturnNotPrivileged;
    if(q.operation==Ath9kAdvEvent){
        // A foreground scan may finish with no next timer callback.
        d->publishAdvancedScanCompletion();
        if(a->count){
            reply=a->events[a->head];a->head=(a->head+1)%a->capacity;--a->count;
            if(reply.eventType==Ath9kEventScanDone){
                a->scanState=Ath9kAdvancedState::ScanIdle;
                d->setProperty("Ath9kExternalScanDoneEvents",++a->scanDoneEvents,64);
            }
        }
        else d->advancedSnapshot(reply);
        return kIOReturnSuccess;
    }
    if(q.operation==Ath9kAdvRelease){d->releaseAdvancedClient(client);d->advancedSnapshot(reply);return kIOReturnSuccess;}
    if(q.operation==Ath9kAdvCancelScan){
        if(a->scanState==Ath9kAdvancedState::ScanRunning&&(!q.cookie||q.cookie==a->scanCookie))
            d->cancelControlScan();
        d->advancedSnapshot(reply);return kIOReturnSuccess;
    }
    if(q.operation==Ath9kAdvDisconnect){
        if(q.dataLength!=0&&q.dataLength!=2)return kIOReturnBadArgument;
        const uint8_t unspecified[6]={};
        if(q.dataLength&&(q.association!=a->association||q.generation!=d->_resetGeneration||
           (!W::equal(q.bssid,r->station.config.bssid,6)&&!W::equal(q.bssid,unspecified,6))))return kIOReturnNotReady;
        const uint16_t reason=q.dataLength?W::le16(q.data):3;
        if(!reason)return kIOReturnBadArgument;
        d->beginVoluntaryDisconnect(reason);
        if(!d->_systemSleeping&&d->_devicePowerOn&&!d->_passivePowerBlocked)(void)d->armControlTimer(1);
        else c->cancel=c->forget=false;
        d->advancedSnapshot(reply);return kIOReturnSuccess;
    }
    if(c->disconnectTXPending){
        if((q.operation==Ath9kAdvKey&&q.algorithm==Ath9kKeyNone)||(q.operation==Ath9kAdvPort&&!q.flags)){
            d->advancedSnapshot(reply);return kIOReturnSuccess;
        }
        return kIOReturnBusy;
    }
    if(d->_recoveryUncertain||r->retainedForSafety)return kIOReturnNotReady;
    if(q.generation&&q.generation!=d->_resetGeneration)return kIOReturnNotReady;
    const bool sleeping=d->_systemSleeping||!d->_devicePowerOn||d->_passivePowerBlocked;
    if(q.operation==Ath9kAdvScan){
        if(a->scanState!=Ath9kAdvancedState::ScanIdle)return kIOReturnBusy;
        if(q.flags&~uint32_t(Ath9kAdvActiveScan|Ath9kAdvBackground))return kIOReturnBadArgument;
        if(q.scanChannelMask&&!(q.scanChannelMask&c->rxMask))return kIOReturnNotPermitted;
        const bool active=(q.flags&Ath9kAdvActiveScan)!=0;
        if(sleeping){
            auto &scan=a->deferredScan;
            scan.pending=true;scan.active=active;scan.channels=uint16_t(q.scanChannelMask);
            scan.length=uint8_t(q.ssidLength);memcpy(scan.ssid,q.ssid,scan.length);
            c->owned=true;c->phase=Ath9kSleeping;
            d->setProperty("Ath9kExternalDeferredScan","awaiting-power-on");
        }else{
            const auto result=d->startAdvancedScan(active,q.ssid,q.ssidLength,uint16_t(q.scanChannelMask));
            if(result!=kIOReturnSuccess)return result;
        }
        a->scanState=Ath9kAdvancedState::ScanRunning;a->scanCookie=q.cookie;
        // The queued control retune owns link-down and physical TX/RX stop.
        // Do not change the live AID/key registers from this ABI request.
        d->advancedSnapshot(reply);return kIOReturnSuccess;
    }
    if(sleeping)return kIOReturnNotReady;
    if(a->background){
        auto *b=a->background;
        // EAPOL/key operations on the home channel must not fail merely
        // because a scan was requested. RX has already requested a PM=0
        // return before handing this handshake to the external SME.
        const bool handshake=q.operation==Ath9kAdvKey||q.operation==Ath9kAdvEAPOL||q.operation==Ath9kAdvPort;
        if(!handshake||b->detached||c->channel!=b->home||r->station.phase!=W::Phase::Associated)return kIOReturnBusy;
        b->remaining=0;b->cancel=true;b->phase=Ath9kBackgroundState::Exit;
        b->waiting=b->acked=false;b->attempts=0;b->deadline=integratedNowMs(d)+2000;
    }
    if(q.operation==Ath9kAdvKey&&q.algorithm==Ath9kKeyNone&&!a->active){d->advancedSnapshot(reply);return kIOReturnSuccess;}
    if(q.operation==Ath9kAdvAuthenticate){
        if(!(q.flags&Ath9kAdvContinue)&&c->cache.provisional(q.bssid,integratedNowMs(d)))return kIOReturnNotReady;
        const Ath9k::ChannelSpec spec{uint8_t(q.channel),int8_t(q.secondary)};
        if(!q.ssidLength||!W::unicast(q.bssid)||!spec.valid()||q.channel>13||q.secondary<-1||q.secondary>1||(q.secondary&&!(q.flags&Ath9kAdvHT))||
           (q.security!=0&&q.security!=1&&q.security!=3&&q.security!=4)||q.dataLength<30||q.dataLength>1024||
           q.data[0]!=0xb0||!localManagement(q.data,q.dataLength,d->_macAddress,q.bssid))return kIOReturnBadArgument;
        const unsigned algorithm=W::le16(q.data+24);if(algorithm!=0&&algorithm!=2&&algorithm!=3)return kIOReturnUnsupported;
        // Cached SAE uses Open System authentication while preserving SAE AKM
        // and mandatory PMF. It is a distinct, explicit session contract.
        const bool cachedSAE=(q.flags&Ath9kAdvPMKSACached)!=0;
        if(cachedSAE&&(q.security!=Ath9kSecuritySAE||algorithm!=0))return kIOReturnNotPermitted;
        const bool ft=(q.flags&Ath9kAdvFT)!=0;
        // The SME has validated the FT action response on the current
        // link. This request prepares the new channel, never opens its port.
        if((q.flags&Ath9kAdvFTOverDS)&&(!ft||cachedSAE||(q.flags&Ath9kAdvContinue)||
           !a->active||!a->associatedNotified||!r->stationLink||q.association!=a->association||
           q.generation!=d->_resetGeneration||q.security!=a->security||q.dataLength!=30||
           r->station.config.ssidLength!=q.ssidLength||!W::equal(q.ssid,r->station.config.ssid,q.ssidLength)||
           W::equal(q.bssid,r->station.config.bssid,6)))return kIOReturnNotPermitted;
        if(ft&&(algorithm!=2||!q.security))return kIOReturnNotPermitted;
        if(algorithm==2&&!ft)return kIOReturnNotPermitted;
        if(q.security==Ath9kSecuritySAE&&algorithm!=3&&!cachedSAE&&!ft)return kIOReturnNotPermitted;
        if(q.security!=Ath9kSecuritySAE&&algorithm==3)return kIOReturnNotPermitted;
        if(q.powerLimitTwiceDb<1||q.powerLimitTwiceDb>63)return kIOReturnBadArgument;
        if(!Ath9kRuntime::allowed9287HT(d->_boardCalibration.opCapFlags,q.flags&Ath9kAdvHT,q.secondary!=0))
            return kIOReturnUnsupported;
        if(q.secondary&&c->coexist.restricted(integratedNowMs(d)))return kIOReturnNotPermitted;
        const bool continuation=(q.flags&Ath9kAdvContinue)&&a->active&&r->active&&r->stationConfigured&&r->station.phase==W::Phase::Authenticating&&
            q.association==a->association&&q.powerLimitTwiceDb==c->requestedPower&&
            q.ssidLength==r->station.config.ssidLength&&W::equal(q.ssid,r->station.config.ssid,q.ssidLength)&&q.secondary==r->station.config.secondary&&q.security==a->security&&q.channel==r->station.config.channel&&W::equal(q.bssid,r->station.config.bssid,6);
        // Checked atomically on the radio workloop, after the caller's Query.
        if((q.flags&Ath9kAdvContinue)&&(!continuation||q.cookie<a->authCookie))return kIOReturnNotReady;
        if(!continuation&&W::le16(q.data+26)!=1)return kIOReturnNotPermitted;
        if(!continuation){
            Ath9k::Regulatory::Decision powerDecision;
            if(Ath9k::AR9287Regulatory::prepare(d->_boardCalibration,c->country,spec.primary,q.powerLimitTwiceDb,
                powerDecision,c->channelPlan,spec.secondary)!=Ath9k::Regulatory::Result::Ready)return kIOReturnNotPermitted;
            if(c->scan||c->pending||c->waiting||c->cancel)return kIOReturnBusy;
            auto decision=Ath9k::Regulatory::decide(d->_boardCalibration.regulatoryDomain[0],c->country,spec,q.powerLimitTwiceDb);
            if(decision.result!=Ath9k::Regulatory::Result::Ready)return kIOReturnNotPermitted;
            if(a->association==UINT32_MAX)return kIOReturnNoResources;
            a->roamHold=r->stationLink;a->roamDeadline=integratedNowMs(d)+15000;
            ++a->association;a->clearEvents();a->clearM4();a->authorizeRequested=a->m4Acknowledged=a->associatedNotified=false;
            a->assocComebackAt=0;
            a->active=true;a->security=q.security;a->flags=q.flags;if(q.security==3)a->flags|=Ath9kAdvPMF;
            auto &profile=c->profile;AthSecurity::wipe(&profile,sizeof(profile));profile.version=1;profile.size=sizeof(profile);
            profile.ssidLength=q.ssidLength;memcpy(profile.ssid,q.ssid,q.ssidLength);memcpy(profile.bssid,q.bssid,6);memcpy(profile.country,c->country,2);
            profile.channel=q.channel;profile.security=q.security?Ath9kWPA2PSK:Ath9kOpen;profile.powerLimitTwiceDb=q.powerLimitTwiceDb;
            c->requestedPower=q.powerLimitTwiceDb;c->powerSources=0;
            profile.flags=(q.flags&Ath9kAdvHT?Ath9kHT20:0)|(q.secondary>0?Ath9kHT40Plus:q.secondary<0?Ath9kHT40Minus:0)|
                (q.flags&Ath9kAdvHWCCMP?Ath9kHardwareCCMP:0)|
                (q.flags&Ath9kAdvPowerSave?Ath9kPowerSave:0)|(q.flags&Ath9kAdvTXAMSDU?Ath9kTXAMSDU:0);
            c->profileValid=true;c->owned=true;c->pending=true;c->phase=Ath9kPreparing;c->error[0]=0;
            d->removeProperty("Ath9kControlLastError");
            d->removeProperty("Ath9kControlInitialRadioFailure");
        }
        a->authAlgorithm=algorithm;a->flags=(a->flags&~uint32_t(Ath9kAdvFT|Ath9kAdvPMKSACached))|(q.flags&(Ath9kAdvFT|Ath9kAdvPMKSACached));
        memcpy(a->authFrame,q.data,q.dataLength);a->authLength=q.dataLength;a->authCookie=q.cookie;a->readyPending=true;
        ++a->authRequests;
        if(!d->armControlTimer(1))return kIOReturnError;
        d->advancedSnapshot(reply);return kIOReturnSuccess;
    }
    if(!a->active||q.association!=a->association||!r->active||!r->stationConfigured||!d->_iqIntegratedReport.iqValid)return kIOReturnNotReady;
    if(q.operation==Ath9kAdvAssociate){
        const bool associating=r->station.phase==W::Phase::Associating;
        const bool comeback=associating&&a->assocComebackAt;
        if(q.flags&Ath9kAdvContinue){
            if(!associating||comeback||q.cookie!=a->assocCookie||q.dataLength!=a->associationIELength||
               memcmp(q.data,a->associationIEs,q.dataLength))return kIOReturnNotReady;
        }else if(comeback){
            if(q.generation!=d->_resetGeneration||q.cookie<=a->assocCookie||integratedNowMs(d)<a->assocComebackAt)
                return kIOReturnNotReady;
        }else if(r->station.phase!=W::Phase::Authenticating)return kIOReturnNotReady;
        if(q.dataLength<(q.data[0]==0x20?34U:28U)||q.dataLength>1024||(q.data[0]!=0&&q.data[0]!=0x20)||
           !localManagement(q.data,q.dataLength,d->_macAddress,r->station.config.bssid))return kIOReturnBadArgument;
        if((a->flags&Ath9kAdvFT)&&q.data[0]!=0x20)return kIOReturnNotPermitted;
        if(a->security==3&&!(q.flags&Ath9kAdvPMF))return kIOReturnNotPermitted;
        if(!W::validAssociationHT(r->station.config,q.data,q.dataLength))return kIOReturnUnsupported;
        if(!d->enqueueStationControl(q.data,q.dataLength))return kIOReturnNoResources;
        if(comeback){
            a->assocComebackAt=0;
            d->setProperty("Ath9kExternalAssociationComebackStatus","retry-queued");
        }
        a->flags=(a->flags&~uint32_t(Ath9kAdvPMF))|(q.flags&Ath9kAdvPMF);
        if(r->security)r->security->pmf.negotiated=(a->flags&Ath9kAdvPMF)!=0;
        r->station.phase=W::Phase::Associating;r->station.pendingAuth=r->station.pendingAssoc=false;
        a->assocCookie=q.cookie;a->associationIELength=q.dataLength;memcpy(a->associationIEs,q.data,q.dataLength);
    }else if(q.operation==Ath9kAdvManagement){
        if(!localManagement(q.data,q.dataLength,d->_macAddress,r->station.config.bssid)||
           (q.data[0]!=0xd0&&q.data[0]!=0xc0&&q.data[0]!=0xa0))return kIOReturnBadArgument;
        if(!d->enqueueStationControl(q.data,q.dataLength))return kIOReturnNoResources;
    }else if(q.operation==Ath9kAdvEAPOL){
        if(q.dataLength<4||q.dataLength>1500||r->station.phase!=W::Phase::Associated)return kIOReturnBadArgument;
        auto *frame=r->managementScratch;uint8_t ethernet[14]={};memcpy(ethernet,r->station.config.bssid,6);memcpy(ethernet+6,d->_macAddress,6);ethernet[12]=0x88;ethernet[13]=0x8e;
        // Packet workspace is heap-owned, including fragmented EAP-TLS.
        memcpy(r->externalFrame,ethernet,14);memcpy(r->externalFrame+14,q.data,q.dataLength);
        const auto n=r->station.encapsulate(r->externalFrame,q.dataLength+14,frame,sizeof(r->managementScratch));
        size_t outputLength=n;
        if((q.flags&Ath9kAdvEncrypted)&&n){if(!r->security)return kIOReturnNotReady;
            outputLength=Ath9k::CCMP::encrypt(r->security->ccmp,frame,n,r->security->transmitFrame,sizeof(r->security->transmitFrame));
            frame=r->security->transmitFrame;}
        const unsigned response=Ath9kPairwiseResponse(q.data,q.dataLength);
        if(response==4&&(!q.cookie||outputLength>sizeof(a->m4Frame)))return kIOReturnBadArgument;
        if(!outputLength||!d->enqueueStationFrame(frame,outputLength,false))return kIOReturnNoResources;
        const auto slot=(r->txHead+r->txCount-1)%R::txCapacity;r->txEAPOL[slot]=true;
        if(response)a->clearM4();
        if(response==4){
            a->m4Cookie=r->txExternalM4[slot]=q.cookie;a->m4AwaitingPTK=true;
            a->m4Length=unsigned(outputLength);memcpy(a->m4Frame,frame,outputLength);
        }
    }else if(q.operation==Ath9kAdvKey){
        if(!r->security||q.dataLength!=q.sequenceLength+(q.algorithm==Ath9kKeyNone?0U:16U))return kIOReturnBadArgument;
        uint64_t sequence=0;for(unsigned i=0;i<q.sequenceLength;++i)sequence|=uint64_t(q.data[i])<<(8*i);
        if(q.algorithm==Ath9kKeyCCMP&&((q.flags&Ath9kAdvPairwise)?(q.keyIndex||!W::equal(q.bssid,r->station.config.bssid,6)):q.keyIndex>3))return kIOReturnBadArgument;
        if(q.algorithm==Ath9kKeyNone&&(q.keyIndex>5||((q.flags&Ath9kAdvPairwise)&&q.keyIndex)))return kIOReturnBadArgument;
        const bool dataKey=q.algorithm==Ath9kKeyCCMP||(q.algorithm==Ath9kKeyNone&&q.keyIndex<4);
        const auto &old=(q.flags&Ath9kAdvPairwise)?r->security->ccmp.pairwise:r->security->ccmp.group[q.keyIndex&3U];
        const bool changed=dataKey&&(q.algorithm==Ath9kKeyNone?old.installed:!old.installed||!AthSecurity::equal(old.bytes,q.data+q.sequenceLength,16));
        if(changed&&r->station.config.hardwareRXCCMP&&!d->beginHardwareKeyUpdate())return kIOReturnError;
        if(q.algorithm==Ath9kKeyCCMP){
            const bool pairwise=(q.flags&Ath9kAdvPairwise)!=0;if((pairwise&&q.keyIndex)||(!pairwise&&q.keyIndex>3))return kIOReturnBadArgument;
            if(pairwise&&!W::equal(q.bssid,r->station.config.bssid,6))return kIOReturnBadArgument;
            if(changed&&pairwise&&r->txInFlight){if(!d->stopStationTX(false))return kIOReturnError;r->txBlocked=false;}
            if(pairwise){if(r->security->ccmp.pairwise.install(q.data+q.sequenceLength,sequence)){
                    r->security->ccmp.txPN=0;r->txCount=0;r->fragments.reset();r->reorder.dropPending();r->hardwareKeys.invalidate();
                    if(r->stationLink&&r->security->authorized){
                        a->roamHold=true;a->roamDeadline=integratedNowMs(d)+15000;
                    }
                    r->security->authorized=false;
                    if(!q.cookie||q.cookie!=a->m4Cookie||!a->m4AwaitingPTK)a->clearM4();
                }
                a->m4AwaitingPTK=false;}
            else if(r->security->ccmp.group[q.keyIndex].install(q.data+q.sequenceLength,sequence)){
                r->fragments.reset();r->reorder.dropPending();r->hardwareKeys.invalidate();}
        }else if(q.algorithm==Ath9kKeyBIPCMAC128){if(!r->security->pmf.install(q.keyIndex,q.data+q.sequenceLength,16,sequence))return kIOReturnBadArgument;}
        else if(q.algorithm==Ath9kKeyNone){
            r->fragments.reset();r->reorder.dropPending();
            if(q.flags&Ath9kAdvPairwise){
                if(r->txInFlight&&!d->stopStationTX(false))return kIOReturnError;
                r->txCount=0;r->security->ccmp.pairwise.clear();r->hardwareKeys.invalidate();
                r->security->authorized=false;a->authorizeRequested=false;a->clearM4();}
            else if(q.keyIndex<4)r->security->ccmp.group[q.keyIndex].clear();
            else{
                auto &pmf=r->security->pmf;
                AthSecurity::wipe(&pmf.keys[q.keyIndex-4],sizeof(Ath9k::PMF::GroupKey));
                if(pmf.negotiated&&!pmf.keys[0].installed&&!pmf.keys[1].installed)r->security->authorized=false;
            }
            if(!r->security->authorized){a->roamHold=false;d->stationLinkUpdate();}
        }else return kIOReturnUnsupported;
        if(changed){r->fragments.reset();r->reorder.dropPending();
            if(r->cryptoEpoch==UINT64_MAX){d->controlFailure("crypto-epoch-exhausted");return kIOReturnNoResources;}
            ++r->cryptoEpoch;}
        if(r->keyUpdateInProgress&&!d->finishHardwareKeyUpdate())return kIOReturnError;
        // An idle proof may have stopped the descriptor containing this
        // handshake's M4. Restore the exact wire image, including its old-key
        // IV on rekey, before waiting for a real completion from this session.
        if(changed&&a->m4Cookie&&!a->m4Acknowledged&&a->m4Length){
            bool queued=false;
            if(r->txInFlight)for(unsigned j=r->txBatchDone;j<r->txBatchCount;++j)queued|=r->txSlots[j].externalM4==a->m4Cookie;
            for(unsigned j=0;j<r->txCount;++j)queued|=r->txExternalM4[(r->txHead+j)%R::txCapacity]==a->m4Cookie;
            if(!queued){
                if(!d->enqueueStationFrame(a->m4Frame,a->m4Length,false)){d->controlFailure("m4-queue-restore-failed");return kIOReturnError;}
                const auto i=(r->txHead+r->txCount-1)%R::txCapacity;
                r->txEAPOL[i]=true;r->txExternalM4[i]=a->m4Cookie;
            }
        }
    }else if(q.operation==Ath9kAdvPort){
        if(!q.flags&&r->stationLink&&r->station.phase==W::Phase::Associated){
            a->roamHold=true;a->roamDeadline=integratedNowMs(d)+15000;}
        if((q.flags&Ath9kAdvFT)&&(!(a->flags&Ath9kAdvFT)||!a->associatedNotified))return kIOReturnNotPermitted;
        if((q.flags&Ath9kAdvFT)&&(q.flags&1U)){
            if(!r->security||!r->security->ccmp.pairwise.installed||
               ((a->flags&Ath9kAdvPMF)&&!r->security->pmf.keys[0].installed&&!r->security->pmf.keys[1].installed))return kIOReturnNotReady;
            a->m4Acknowledged=true;a->flags&=~uint32_t(Ath9kAdvFT);}
        a->authorizeRequested=(q.flags&1U)!=0;
        if(r->security)r->security->authorized=a->authorizeRequested&&a->m4Acknowledged&&r->security->ccmp.pairwise.installed&&
            (!(a->flags&Ath9kAdvPMF)||r->security->pmf.keys[0].installed||r->security->pmf.keys[1].installed);
        d->stationLinkUpdate();
    }else return kIOReturnBadArgument;
    if(!d->armStationTXTimer())return kIOReturnError;
    d->advancedSnapshot(reply);return kIOReturnSuccess;
}
void Ath9kPCIDevice::invalidateExternalAssociation(uint16_t reason,const uint8_t *frame,size_t length,const char *source){
    auto *a=_advanced;auto *r=_passiveRX;
    if(!a||!a->active)return;
    setProperty("Ath9kExternalLastDisconnectSource",source);
    setProperty("Ath9kExternalLastDisconnectReason",static_cast<UInt64>(reason),16);
    a->readyPending=a->associatePending=a->authorizeRequested=a->m4Acknowledged=false;
    a->associatedNotified=a->roamHold=false;a->active=false;a->clearM4();
    a->assocComebackAt=0;
    // A verified management frame can alias the crypto workspace. Queue its
    // public reason/header before revoking and wiping that workspace.
    advancedEvent(Ath9kEventDisconnected,frame,length,0,reason);
    if(r){r->fragments.reset();r->reorder.dropPending();r->hardwareKeys.invalidate();
        if(r->security)r->security->forget();}
}
void Ath9kPCIDevice::advancedTick(uint64_t now){
    auto *a=_advanced;auto *r=_passiveRX;auto *c=_control;if(!a||!a->owner||!r||!c)return;
    if(a->fatal){a->fatal=false;a->active=a->roamHold=false;controlFailure("supplicant-event-overflow");return;}
    publishAdvancedScanCompletion();
    if(a->roamHold&&now>=a->roamDeadline){a->roamHold=false;stationLinkUpdate();}
    if(a->readyPending&&!c->pending&&!c->waiting&&!c->cancel&&r->active&&r->stationConfigured&&
       _iqIntegratedReport.iqValid&&!r->txBlocked&&r->station.rateCount){
        r->station.phase=W::Phase::Authenticating;r->station.pendingAuth=false;r->station.deadline=now+20000;
        if(a->flags&Ath9kAdvFTOverDS){
            a->readyPending=false;
            advancedEvent(Ath9kEventReady,nullptr,0,0,0,a->authCookie);
            return;
        }
        W::put16(a->authFrame+22,uint16_t((r->station.sequence++&4095U)<<4));
        if(enqueueStationControl(a->authFrame,a->authLength)){
            ++a->authFramesQueued;a->readyPending=false;
            removeProperty("Ath9kExternalLastAuthPreparationFailure");
            advancedEvent(Ath9kEventReady,nullptr,0,0,0,a->authCookie);
            (void)armStationTXTimer();
        }
    }
    if(a->active&&a->associatedNotified&&r->station.phase==W::Phase::Backoff){
        invalidateExternalAssociation(r->station.reason,nullptr,0,
            r->station.reason==4?"peer-activity-timeout":"station-backoff");}
}
bool Ath9kPCIDevice::advancedManagement(const uint8_t *p,size_t n,const Ath9k::RXReorder::CryptoTag *tag){
    auto *a=_advanced;auto *r=_passiveRX;if(!a||!a->active||!r||!r->station.config.externalMLME||n<24)return false;
    if(!W::equal(p+10,r->station.config.bssid,6)||!W::equal(p+16,r->station.config.bssid,6)||
       (!(p[4]&1U)&&!W::equal(p+4,_macAddress,6)))return true;
    const auto subtype=p[0];
    if(subtype!=0xb0&&subtype!=0x10&&subtype!=0x30&&subtype!=0xa0&&subtype!=0xc0&&subtype!=0xd0)return false;
    if(subtype==0xb0&&n>=30){++a->authResponses;a->lastAuthStatus=W::le16(p+28);}
    bool verifiedAction=false;
    if(r->security&&r->security->pmf.negotiated&&r->security->ccmp.pairwise.installed&&Ath9k::PMF::robust(p,n)){
        size_t used=0;
        if(p[4]&1U)used=Ath9k::PMF::verifyGroup(r->security->pmf,p,n,r->security->receiveFrame,sizeof(r->security->receiveFrame));
        else if(p[1]&0x40U)used=tag&&tag->decrypted?
            Ath9k::PMF::decryptHardware(r->security->ccmp,p,n,r->security->receiveFrame,sizeof(r->security->receiveFrame),tag->index,tag->epoch,r->cryptoEpoch):
            Ath9k::PMF::decrypt(r->security->ccmp,p,n,r->security->receiveFrame,sizeof(r->security->receiveFrame));
        else{++r->security->pmf.unprotected;if(p[0]==0xa0||p[0]==0xc0)advancedEvent(Ath9kEventManagement,p,n,0,1);return true;}
        if(!used)return true;
        p=r->security->receiveFrame;n=used;verifiedAction=true;
    }
    if(subtype==0xd0&&controlSwitchAction(p,n,verifiedAction))return true;
    if(subtype==0x10||subtype==0x30){
        // Only a response to the pending request can change the link. Keep
        // the original subtype and IEs for the SME's reassociation checks.
        if(r->station.phase!=W::Phase::Associating||a->associationIELength<28||a->assocComebackAt||
           subtype!=(a->associationIEs[0]|0x10U)||n<30||n>ATH9K_ADVANCED_FRAME||
           !W::equal(p+4,_macAddress,6)||(p[1]&0x43U))return true;
        const auto now=integratedNowMs(this);
        const uint16_t status=W::le16(p+26);
        ++a->associationResponses;a->lastAssociationStatus=status;
        constexpr uint16_t kAssociationRejectedTemporarily=30;
        if(status==kAssociationRejectedTemporarily){
            uint32_t tu=0;
            if(Ath9kAssociationComebackInterval(p+30,n-30,tu)){
                // Use the start of the millisecond containing the deadline.
                // The SME enforces the full interval at microsecond precision.
                const uint64_t retryAt=now+uint64_t(tu)*1024U/1000U;
                a->assocComebackAt=retryAt?retryAt:1;
                r->station.status=status;
                // The AP answered this request. Discard any pre-association
                // retransmits still in software; DMA completion keeps ownership.
                r->txCount=0;
                setProperty("Ath9kExternalAssociationComebackTU",static_cast<UInt64>(tu),32);
                setProperty("Ath9kExternalAssociationComebackStatus","waiting");
                advancedEvent(Ath9kEventManagement,p,n);
                return true;
            }
            removeProperty("Ath9kExternalAssociationComebackTU");
            setProperty("Ath9kExternalAssociationComebackStatus","missing-or-invalid-interval");
        }
        if(r->station.managementFrame(p,n,now)){a->associatedNotified=true;advancedEvent(Ath9kEventAssociated,p,n);}
        else if(status)advancedEvent(Ath9kEventManagement,p,n);
        stationLinkUpdate();return true;
    }
    if(subtype==0xa0||subtype==0xc0){if(n>=26){r->station.lost(integratedNowMs(this),W::le16(p+24));a->roamHold=false;stationLinkUpdate();}
        invalidateExternalAssociation(n>=26?W::le16(p+24):4,p,n,
            subtype==0xc0?"ap-deauthentication":"ap-disassociation");return true;}
    if(subtype==0xd0&&receiveHTManagement(p,n))return true;
    advancedEvent(Ath9kEventManagement,p,n);return true;
}
bool Ath9kPCIDevice::advancedEAPOL(const uint8_t *p,size_t n){
    auto *a=_advanced;if(!a)return false;
    if(a->background&&p&&n>=4){auto *b=a->background;
        if(!b->detached&&_control&&_control->channel==b->home){
            // Cancel before queueing the event, so a slow TLS/crypto callback
            // cannot race the next control tick into an off-channel reset.
            b->remaining=0;b->cancel=true;b->phase=Ath9kBackgroundState::Exit;
            b->waiting=b->acked=false;b->attempts=0;b->deadline=integratedNowMs(this)+2000;
        }}
    if(!a->active)return false;
    advancedEvent(Ath9kEventEAPOL,p,n);return true;
}
