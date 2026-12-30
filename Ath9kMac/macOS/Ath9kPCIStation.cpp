#include "Ath9kRuntime.hpp"

namespace {
Ath9kConnectionStage nativeConnectionStage(const R &rx){
    using Stage=Ath9kConnectionStage;
    if(!rx.stationConfigured)return Stage::Radio;
    switch(rx.station.phase){
    case W::Phase::Searching:return Stage::Beacon;
    case W::Phase::Authenticating:return Stage::Authentication;
    case W::Phase::Associating:return Stage::Association;
    case W::Phase::Associated:
        if(!rx.security)return Stage::Association;
        if(rx.security->waitingM4ACK)return Stage::WPA2Message4;
        if(rx.security->supplicant.awaitingMessage3())return Stage::WPA2Message3;
        return Stage::WPA2Message1;
    default:return Stage::Radio;
    }
}
}

bool Ath9kPCIDevice::receiveHTManagement(const uint8_t *p,size_t n){
    auto *r=_passiveRX;if(!r||!p||!r->stationLink||!r->station.htActive||n<26||(W::le16(p)&0x00ffU)!=0xd0U||
        (p[1]&0x43U)||!W::equal(p+4,r->station.config.mac,6)||
        !W::equal(p+10,r->station.config.bssid,6)||!W::equal(p+16,r->station.config.bssid,6))return false;
    if(_control&&r->station.config.secondary&&_control->coexist.action(p,n,integratedNowMs(this)))return true;
    ++r->station.management;const auto *body=p+24;const auto length=n-24;
    if(body[0]==7&&body[1]==0){
        const bool oldWide=r->station.txWide();
        if(!r->station.notifyWidth(p,n))return false;
        if(oldWide!=r->station.txWide())r->htRuntimeConfigured=false;
        return true;
    }
    if(body[0]==7&&body[1]==1&&length==3){
        const auto mode=body[2];if(mode!=0&&mode!=1&&mode!=3)return false;
        const uint8_t smps=mode==0?3:mode==1?0:1;auto &peer=r->station.htPeer;
        if(!peer.advertisedMCS)peer.advertisedMCS=peer.rxMCS;
        if(smps==peer.smps)return true;
        const bool blocked=r->txBlocked;uint16_t abandoned=0;
        if(r->txInFlight)for(unsigned i=r->txBatchDone;i<r->txBatchCount;++i){const auto &slot=r->txSlots[i];
            if(!slot.management&&!slot.eapol&&r->blockAck.transmit(slot.tid).active)abandoned|=uint16_t(1U<<slot.tid);}
        if(r->txInFlight&&!stopStationTX(false)){requestRuntimeRecovery("smps-tx-stop-failed");return false;}
        peer.smps=smps;peer.rxMCS=smps==0?uint16_t(peer.advertisedMCS&255U):peer.advertisedMCS;
        r->txBAProgressMask|=abandoned;r->txBAProgressPending=(r->txBAProgressMask&1U)!=0;
        r->htRuntimeConfigured=false;r->txBlocked=blocked;return true;
    }
    if(body[0]!=3)return false;
    if(body[1]==1)return r->blockAck.response(body,length,integratedNowMs(this));
    if(body[1]==2){unsigned tid=0;bool originator=false;
        if(!r->blockAck.receiveDelete(body,length,tid,originator,integratedNowMs(this)))return false;
        if(originator)r->reorder.stop(tid);
        return true;
    }
    if(body[1]!=0||length<9)return false;
    const unsigned candidate=(W::le16(body+3)>>2)&15U;const auto previous=r->blockAck.rx[candidate];
    bool changed=false;unsigned tid=0;
    const auto reply=r->blockAck.receiveRequest(body,length,r->baScratch,changed,tid,integratedNowMs(this));if(!reply)return false;
    const auto header=r->station.header(r->managementScratch,sizeof(r->managementScratch),0xd0);
    memcpy(r->managementScratch+header,r->baScratch,reply);
    if(!enqueueStationControl(r->managementScratch,header+reply)){r->blockAck.rx[candidate]=previous;return false;}
    if(changed){const auto &agreement=r->blockAck.rx[tid];
        if(!r->reorder.start(tid,agreement.sequence,agreement.window))return false;}
    return true;
}

bool Ath9kPCIDevice::receiveHTControl(const uint8_t *p,size_t n){
    auto *r=_passiveRX;if(!r||!r->stationLink||!r->station.htActive||!p||n!=20||
        !W::equal(p+4,r->station.config.mac,6)||!W::equal(p+10,r->station.config.bssid,6))return false;
    const auto control=W::le16(p+16),sequence=W::le16(p+18);
    if((control&0xfffU)!=4U||(sequence&15U))return false;
    return r->reorder.bar(control>>12,sequence>>4,this,deliverOrderedStationData);
}

void Ath9kPCIDevice::stationLinkUpdate() {
    auto *r=_passiveRX;if(!r)return;
    if(_control&&_control->disconnectTXPending&&!_recoveryUncertain&&!_systemSleeping&&
       !_passivePowerBlocked&&!r->rfKillBlocked&&_networkEnabled)return;
    if(_advanced&&_advanced->background&&!_recoveryUncertain&&!_systemSleeping&&!_passivePowerBlocked&&!r->rfKillBlocked&&_networkEnabled)return;
    if(_advanced&&_advanced->roamHold&&!_recoveryUncertain&&!_systemSleeping&&!_passivePowerBlocked&&!r->rfKillBlocked&&_networkEnabled){
        const bool ready=r->active&&r->stationConfigured&&r->station.phase==W::Phase::Associated&&(!r->security||r->security->authorized);
        if(!ready)return;
        _advanced->roamHold=false;
        r->linkRXRateKbps=r->linkTXRateKbps=0;
    }
    if(r->security&&r->security->begun&&
        (r->station.phase==W::Phase::Disabled||r->station.phase==W::Phase::Backoff)){
        r->security->reset();r->txCount=0;
    }
    if(r->active&&r->stationConfigured){
        const uint16_t aid=r->station.phase==W::Phase::Associated?r->station.aid:0;
        if(aid)r->lastAssociatedAID=aid;
        if(aid!=r->programmedAID){
            const E::Bus tx{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};const uint8_t *b=r->station.config.bssid;
            if(!T::write(tx,0x800c,b[4]|(uint32_t(b[5])<<8)|(uint32_t(aid)<<16))){
                E::fail(r->engine,0x800c,"association-id-write");r->station.lost(integratedNowMs(this),1);
            }else r->programmedAID=aid;
        }
    }
    const bool link=_networkEnabled&&!r->rfKillBlocked&&!_recoveryUncertain&&!_passivePowerBlocked&&r->active&&r->stationConfigured&&r->station.phase==W::Phase::Associated&&
        (!r->security||r->security->authorized);
    auto *c=_control;
    if(c&&c->profileValid&&(c->waiting||c->phase==Ath9kConnecting)&&!c->scan&&!c->pending&&!c->cancel&&
       !r->station.config.externalMLME){
        c->connectedOnce|=link;
        // Keep the furthest stage even if a later retry has returned to searching.
        const auto stage=nativeConnectionStage(*r);
        if(stage>c->connectionStage)c->connectionStage=stage;
    }
    const bool linkChanged=link!=r->stationLink;
    if(linkChanged){
        // Keep the old published link until the PCI owner takes over a
        // failed stop, so its nested stop/reset still sends link-down once.
        if(!link&&r->active&&r->txInFlight&&!stopStationTX(false)){
            requestRuntimeRecovery("link-down-tx-stop-failed");return;
        }
        r->stationLink=link;
        r->linkRXRateKbps=r->linkTXRateKbps=0;
        if(link){
            ++r->linkUps;
            r->nextKeepaliveMs=integratedNowMs(this)+30000;
            r->powerSave.reset(r->station.config.powerSave);r->powerSave.activity(integratedNowMs(this));
            if(r->useLegacyRateControl)(void)r->rateControl.configure(r->station.rates,r->station.rateCount,r->station.txRate,r->station.shortPreamble());
        }
        if(!link){r->txCount=0;
            r->nextKeepaliveMs=0;
            r->powerSave.reset();
            const bool rekey=r->active&&r->station.htActive&&r->station.phase==W::Phase::Associated&&
                r->security&&r->security->waitingM4ACK;
            // A controlled-port closure does not change the peer's PHY or
            // BA agreement. Keep the HT table and its configuration flag
            // together; old-key buffered ciphertext must still be dropped.
            if(rekey)r->reorder.dropPending();
            else{r->rateControl=LRC::State();r->htRateControl.reset();
                r->reorder.reset();r->blockAck.reset();r->txBAProgressMask=0;r->txBAProgressPending=false;r->htRuntimeConfigured=false;}
            r->txBlocked=r->rfKillBlocked||r->retainedForSafety||_recoveryUncertain;
        }
        if(_networkSink.link)_networkSink.link(_networkSink.context,r->stationLink);
        (void)_hardwareLifecycle.associated(r->stationLink);
    }
    // Per-packet TX kicks must not allocate strings or take IORegistry
    // property locks for values that did not change. Periodic diagnostics
    // still publish the full snapshot; real link notifications are intact.
    if(!r->stationStatePublished||r->publishedPhase!=r->station.phase)
        setProperty("Ath9kStationState",W::name(r->station.phase));
    if(!r->stationStatePublished||linkChanged)setProperty("Ath9kStationLink",r->stationLink);
    r->publishedPhase=r->station.phase;r->stationStatePublished=true;
}

bool Ath9kPCIDevice::networkMAC(uint8_t mac[6]) const {
    if(!mac||!W::unicast(_macAddress))return false;
    memcpy(mac,_macAddress,6);return true;
}

UInt64 Ath9kPCIDevice::networkNominalBitsPerSecond() const{
    const auto *r=_passiveRX;if(!r||!r->station.htActive)return 54000000;
    uint32_t speed=0;for(unsigned i=0;i<16;++i)if(r->station.htPeer.rxMCS&(1U<<i)){
        const auto kbps=Ath9k::HT20::kbps(uint8_t(0x80+i),r->station.ht40Active?r->station.htPeer.shortGI40:r->station.htPeer.shortGI,r->station.ht40Active);if(kbps>speed)speed=kbps;}
    return UInt64(speed)*1000U;
}

void Ath9kPCIDevice::networkSink(const Ath9kNetworkSink &sink){
    Ath9kNetworkSink copy=sink;
    if(_iqWorkLoop)(void)_iqWorkLoop->runAction(networkAction,this,nullptr,nullptr,nullptr,&copy);
    else _networkSink=sink;
}

IOReturn Ath9kPCIDevice::networkAction(OSObject *owner,void *data,void *length,void *enable,void *sink) {
    auto *d=static_cast<Ath9kPCIDevice *>(owner);auto *r=d->_passiveRX;
    if(sink){d->_networkSink=*static_cast<Ath9kNetworkSink *>(sink);return kIOReturnSuccess;}
    if(d->_familyStation)return d->familyNetwork(data,length,enable);
    if(enable){
        const bool on=*static_cast<bool *>(enable);
        if(on==d->_networkEnabled)return kIOReturnSuccess;
        d->_networkEnabled=on;
        if(r&&r->stationRequested){
            if(on){if(!r->rfKillBlocked)r->station.enable();r->txBlocked=r->rfKillBlocked;}
            else{d->invalidateExternalAssociation();
                if(r->station.config.hardwareRXCCMP){d->stopPassiveRX("network-interface-disabled",PassiveStopMode::ControlIdle);return kIOReturnSuccess;}
                r->station.disable();r->txCount=0;if(r->security)r->security->reset();
                if(r->active&&!d->stopStationTX()){d->stopPassiveRX("station-disable-tx-stop-failed");return kIOReturnError;}}
            if(r->active&&r->stationConfigured){
                if(!d->setStationACKPolicy(on&&!r->rfKillBlocked&&d->_iqIntegratedReport.iqValid)){
                    d->_networkEnabled=false;r->station.disable();d->stationLinkUpdate();return kIOReturnError;
                }
            }
            d->stationLinkUpdate();
        }
        return kIOReturnSuccess;
    }
    if((d->_advanced&&(d->_advanced->roamHold||d->_advanced->background))||!r||!r->stationLink||(d->_control&&d->_control->owned&&d->_control->cancel)||r->txOutstanding()>=R::txCapacity-2||
        (r->security&&(!r->security->authorized||r->security->pairRekey)))return kIOReturnNoResources;
    const size_t n=*static_cast<size_t *>(length);
    const unsigned i=(r->txHead+r->txCount)%R::txCapacity;
    const auto *ethernet=static_cast<const uint8_t *>(data);
    const size_t used=r->station.encapsulate(ethernet,n,r->txFrames[i],2048);
    if(!used)return kIOReturnBadArgument;
    size_t lengthOut=used;
    if(r->security&&!r->station.config.amsduEnabled&&!r->station.config.hardwareCCMP){const auto begin=workClockUs();++r->ccmpEncryptCalls;
        lengthOut=Ath9k::CCMP::encrypt(r->security->ccmp,r->txFrames[i],used,r->security->transmitFrame,sizeof(r->security->transmitFrame));
        const auto end=workClockUs();if(end>=begin)r->ccmpEncryptTotalUs+=end-begin;
        if(!lengthOut||lengthOut>2048)return kIOReturnBadArgument;
        memcpy(r->txFrames[i],r->security->transmitFrame,lengthOut);}
    r->txLengths[i]=uint16_t(lengthOut);r->txManagement[i]=r->txKeepalive[i]=false;r->txSoftwareRetries[i]=0;
    r->txEAPOL[i]=ethernet[12]==0x88&&ethernet[13]==0x8e;
    r->txAuthorizes[i]=false;++r->txCount;++r->ethernetTX;
    r->txExternalM4[i]=false;r->txPowerNull[i]=Ath9k::PowerSave::Null::None;r->txHardware[i]=false;r->txPlaintext[i]=r->station.config.amsduEnabled||r->station.config.hardwareCCMP;
    r->ethernetTXBytes+=n;
    if(r->txOutstanding()>r->txQueueHighWater)r->txQueueHighWater=r->txOutstanding();
    if(!r->txServicing){
        ++r->txImmediateKicks;
        if(!d->serviceStationTX(integratedNowMs(d))&&r->active)
            d->stopPassiveRX("network-tx-kick-failed",PassiveStopMode::RuntimeTXFailure);
    }
    // The mbuf was accepted already. Never return backpressure after
    // encryption/publication, even if the hardware submission then failed.
    return kIOReturnSuccess;
}

bool Ath9kPCIDevice::networkEnable(bool enabled) {
    return _iqWorkLoop&&_iqWorkLoop->runAction(networkAction,this,nullptr,nullptr,&enabled)==kIOReturnSuccess;
}

bool Ath9kPCIDevice::networkOutput(const uint8_t *bytes,size_t length) {
    return networkOutputStatus(bytes,length)==kIOReturnSuccess;
}

IOReturn Ath9kPCIDevice::networkOutputStatus(const uint8_t *bytes,size_t length) {
    if(!_iqWorkLoop||!bytes||length<14||length>1514)return kIOReturnBadArgument;
    return _iqWorkLoop->runAction(networkAction,this,const_cast<uint8_t *>(bytes),&length);
}

bool Ath9kPCIDevice::processEAPOL(const uint8_t *ether,size_t n){
    if(n>=18&&advancedEAPOL(ether+14,n-14))return true;
    auto *r=_passiveRX;if(!r||!r->security)return false;auto &sec=*r->security;
    using Supplicant=AthSecurity::Supplicant<Ath9kKernelCrypto>;
    const auto result=sec.supplicant.receive(ether,n);
    if(result==Supplicant::Ignore)return true;
    if(result==Supplicant::Fatal){setProperty("Ath9kStationLastSecurityFailure",sec.supplicant.error);
        sec.reset();r->station.lost(integratedNowMs(this),15);stationLinkUpdate();return false;}
    sec.deadline=integratedNowMs(this)+15000;
    if(sec.supplicant.pairwisePending()){
        sec.pairRekey=true;r->txCount=0;
        if(!stopStationTX(false))return failStationSecurity("pairwise-rekey-tx-stop-failed");
        r->txBlocked=false;
    }
    if(result==Supplicant::Keys||result==Supplicant::PairKeys||result==Supplicant::GroupKeys){
        // Drain the old TX context before replacing keys; retained replay
        // state is never reset for an unchanged GTK/TK or retransmitted M3.
        if(!stopStationTX(false))return failStationSecurity("key-install-tx-stop-failed");
        r->txBlocked=false;r->txCount=0;
        if(!sec.installNativeKeys(result==Supplicant::GroupKeys,r->station.config.allowTKIPGroup))
            return failStationSecurity("station-group-key-install-failed");
        if(r->station.config.hardwareRXCCMP){
            // We are inside RX completion. Commit only after the drain returns.
            // Old-RX tags must not authenticate traffic with the new PTK.
            r->nativeKeyPending=true;
            r->reorder.dropPending();
        }
        r->fragments.reset();
        if(result!=Supplicant::GroupKeys)r->reorder.dropPending();
        sec.pairRekey=false;
        if(result!=Supplicant::GroupKeys){sec.waitingM4ACK=true;sec.authorized=false;stationLinkUpdate();}
    }
    const size_t length=r->station.encapsulate(sec.supplicant.output,sec.supplicant.outputLength,sec.transmitFrame,sizeof(sec.transmitFrame));
    if(!length)return failStationSecurity("eapol-response-encapsulation-failed");
    const unsigned slot=(r->txHead+r->txCount)%R::txCapacity;
    if(!enqueueStationFrame(sec.transmitFrame,length,false))return failStationSecurity("eapol-response-queue-failed");
    r->txEAPOL[slot]=true;
    r->txAuthorizes[slot]=sec.waitingM4ACK&&sec.supplicant.outputLength>=21&&
        AthSecurity::be16(sec.supplicant.output+19)==0x030a;
    return true;
}

bool Ath9kPCIDevice::failStationSecurity(const char *reason){
    auto *r=_passiveRX;if(!r)return false;
    setProperty("Ath9kStationLastSecurityFailure",reason);
    if(r->security)r->security->authorized=false;
    // The PCI owner closes the port and isolates both DMA engines. Only
    // its existing verified reset signatures may release quarantined DMA.
    requestRuntimeRecovery(reason);
    return false;
}

bool Ath9kPCIDevice::receiveStationData(const uint8_t *p,size_t n,bool hardwarePadding,const Ath9k::RXReorder::CryptoTag *tag){
    auto *r=_passiveRX;if(!r||!p||n<24)return false;
    // Multicast filters also admit frames from neighboring BSSes. Reject
    // foreign transmitters/directions/receivers before MIC and replay state.
    if((p[0]&0x0fU)!=8||(p[1]&3U)!=2||
        !W::equal(p+10,r->station.config.bssid,6)||
        (!(p[4]&1U)&&!W::equal(p+4,r->station.config.mac,6))){++r->foreignDataDrops;return false;}
    // QoS Null carries no payload. Do not advance a BA window, consume
    // a packet number or deliver data as a side effect of an EOSP notice.
    if(p[0]==0xc8){
        if(!r->stationLink||!r->powerSave.servicePeriod||(n!=26&&!(hardwarePadding&&n==28))||
           (p[1]&0xc4U)||(p[4]&1U)||(p[22]&15U)||(p[24]&0x98U)!=0x10U)return false;
        r->powerSave.endPeriod();return true;
    }
    // The legacy PCU inserts two bytes after a 26-byte QoS header, before
    // the CCMP header/LLC. These DMA padding bytes are not part of the MPDU.
    if(hardwarePadding&&(p[0]&0x80U)){
        if(n<30||n>sizeof(r->rxScratch)||(p[1]&0x80U))return false;
        memcpy(r->rxScratch,p,26);memcpy(r->rxScratch+26,p+28,n-28);
        p=r->rxScratch;n-=2;
    }
    if(r->station.htActive&&(p[0]&0x80U)&&!(p[4]&1U)&&n>=26&&
        r->reorder.tids[p[24]&15U].active){
        r->blockAck.rx[p[24]&15U].lastActivity=integratedNowMs(this);
        r->reorder.taggedDeliver=deliverTaggedStationData;
        return r->reorder.accept(p[24]&15U,p,n,integratedNowMs(this),this,deliverOrderedStationData,tag?*tag:Ath9k::RXReorder::CryptoTag());
    }
    return receiveOrderedStationData(p,n,tag);
}

void Ath9kPCIDevice::deliverOrderedStationData(void *ctx,const uint8_t *p,size_t n){
    (void)static_cast<Ath9kPCIDevice *>(ctx)->receiveOrderedStationData(p,n);
}

void Ath9kPCIDevice::deliverTaggedStationData(void *ctx,const uint8_t *p,size_t n,const Ath9k::RXReorder::CryptoTag &tag){
    (void)static_cast<Ath9kPCIDevice *>(ctx)->receiveOrderedStationData(p,n,&tag);
}
void Ath9kPCIDevice::reportStationTKIPFailure(uint64_t now){
    constexpr uint64_t interval=60000;
    auto *r=_passiveRX;auto &sec=*r->security;
    ++_tkipMICFailures;
    const bool repeated=_tkipFailureSeen&&now>=_lastTKIPMICFailure&&now-_lastTKIPMICFailure<interval;
    _lastTKIPMICFailure=now;_tkipFailureSeen=!repeated;
    // Seal the report before revoking the association. Only this ciphertext
    // may be queued after a countermeasure, never old data or an M4.
    uint8_t report[256];
    const auto wired=sec.supplicant.groupMICFailure(r->ethernetScratch,sizeof(r->ethernetScratch));
    const auto mpdu=wired?r->station.encapsulate(r->ethernetScratch,wired,r->managementScratch,sizeof(r->managementScratch)):0;
    const auto bytes=mpdu?Ath9k::CCMP::encrypt(sec.ccmp,r->managementScratch,mpdu,report,sizeof(report)):0;
    if(repeated){
        _tkipBlockedUntil=now+interval;
        setProperty("Ath9kStationLastSecurityFailure","station-tkip-countermeasures");
        sec.authorized=false;r->txCount=0;r->station.lost(now,14);r->station.deadline=_tkipBlockedUntil;
        stationLinkUpdate();
    }
    if(bytes&&_passiveRX==r&&r->active&&!r->txBlocked&&!_recoveryUncertain&&!r->retainedForSafety&&
       r->station.phase==(repeated?W::Phase::Backoff:W::Phase::Associated)){
        const auto index=(r->txHead+r->txCount)%R::txCapacity;
        if(enqueueStationFrame(report,bytes,false)){r->txEAPOL[index]=true;++_tkipReportsQueued;}
    }
}
bool Ath9kPCIDevice::receiveOrderedStationData(const uint8_t *p,size_t n,const Ath9k::RXReorder::CryptoTag *tag){
    auto *r=_passiveRX;if(!r||!r->active||!p||n<24)return false;
    if((r->station.config.secure&&!r->security)||(_advanced&&_advanced->background&&_advanced->background->detached))return false;
    const bool encrypted=(p[1]&0x40U)!=0;
    const bool tkipGroup=encrypted&&(p[4]&1U)&&r->security&&!r->security->external&&
        r->security->supplicant.keys.groupCipher==AthSecurity::GroupCipher::TKIP;
    if(tkipGroup){
        auto &sec=*r->security;
        if(!r->station.config.allowTKIPGroup||!r->stationLink||!sec.authorized||sec.pairRekey||
           (tag&&tag->decrypted)||integratedNowMs(this)<_tkipBlockedUntil)return false;
        const auto decoded=Ath9k::TKIP::decryptGroup(sec.tkip,p,n,sec.receiveFrame,sizeof(sec.receiveFrame));
        if(decoded.micFailure)reportStationTKIPFailure(integratedNowMs(this));
        if(!decoded.length)return false;
        ++_tkipGroupRX;p=sec.receiveFrame;n=decoded.length;
    }else if(r->security&&encrypted){
        const auto begin=workClockUs();++r->ccmpDecryptCalls;
        const bool hw=tag&&tag->decrypted;
        if(hw&&r->nativeKeyPending){++r->hardwareRXRejected;return false;}
        const size_t decrypted=hw?Ath9k::CCMP::decryptHardware(r->security->ccmp,p,n,r->security->receiveFrame,sizeof(r->security->receiveFrame),tag->index,tag->epoch,r->cryptoEpoch):
            Ath9k::CCMP::decrypt(r->security->ccmp,p,n,r->security->receiveFrame,sizeof(r->security->receiveFrame));
        if(hw){--r->ccmpDecryptCalls;if(decrypted)++r->hardwareRXFrames;else ++r->hardwareRXRejected;}
        const auto end=workClockUs();if(end>=begin)r->ccmpDecryptTotalUs+=end-begin;
        if(!decrypted)return false;
        if(r->security->authorized&&!(p[4]&1U))r->station.protectedPeerRX(integratedNowMs(this));
        p=r->security->receiveFrame;n=decrypted;
    }else if(encrypted)return false;
    if(r->powerSave.servicePeriod&&r->stationLink&&p[0]==0x88&&n>=26&&!(p[4]&1U)&&
       (p[24]&0x18U)==0x10U&&(!r->security||(encrypted&&r->security->authorized)))r->powerSave.endPeriod();
    const uint8_t *assembled=p;
    if(!tkipGroup)n=r->fragments.accept(p,n,encrypted,r->security?r->security->ccmp.lastVerifiedPN:0,integratedNowMs(this),assembled,r->cryptoEpoch);
    if(!n)return false;
    p=assembled;
    const uint32_t rate=tag&&!(p[4]&1U)?tag->phyRateKbps:0;
    if((p[0]&0x80U)&&(p[24]&0x80U)){
        if(!r->stationLink||(r->security&&(!encrypted||!r->security->authorized)))return false;
        const unsigned tid=p[24]&15U;const uint16_t seq=W::le16(p+22)>>4;
        if((p[1]&8U)&&r->station.sequenceSeen[tid]&&r->station.lastSequence[tid]==seq)return false;
        const bool valid=Ath9k::RXData::amsdu(p,n,r->station.config.mac,r->station.config.bssid,
            r->ethernetScratch,this,deliverStationEthernet);
        if(valid){r->station.sequenceSeen[tid]=true;r->station.lastSequence[tid]=seq;
            if(rate)r->linkRXRateKbps=rate;}
        return valid;
    }
    const size_t length=r->station.decapsulate(p,n,r->ethernetScratch,sizeof(r->ethernetScratch));
    if(!length)return false;
    const bool eapol=r->ethernetScratch[12]==0x88&&r->ethernetScratch[13]==0x8e;
    if(r->security){
        if(eapol)return !tkipGroup&&processEAPOL(r->ethernetScratch,length);
        if(!encrypted||!r->security->authorized)return false;
    }else if(eapol)return false;
    if(!r->stationLink)return false;
    if(rate)r->linkRXRateKbps=rate;
    deliverStationEthernet(this,r->ethernetScratch,length);
    return true;
}

void Ath9kPCIDevice::deliverStationEthernet(void *ctx,const uint8_t *ether,size_t length){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    if(!r||!r->stationLink||length<14||length>1514||(ether[12]==0x88&&ether[13]==0x8e))return;
    r->nextKeepaliveMs=integratedNowMs(d)+30000;
    r->powerSave.activity(integratedNowMs(d));
    if(r->powerSave.phase==Ath9k::PowerSave::Phase::Dozing)r->powerSave.exitNeeded=true;
    bool accepted=false;
    if(d->_networkSink.accept)accepted=d->_networkSink.accept(d->_networkSink.context,ether,length);
    else if(d->_networkSink.receive){d->_networkSink.receive(d->_networkSink.context,ether,length);accepted=true;}
    if(accepted){++r->ethernetRX;r->ethernetRXBytes+=length;}
}
