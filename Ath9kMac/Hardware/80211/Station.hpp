#pragma once
#include <stddef.h>
#include <stdint.h>
#include "WPA2Security.hpp"
#include "LegacyTXPolicy.hpp"
#include "HT20.hpp"
#include "ChannelSpec.hpp"
#include "AssociationComeback.hpp"
#include "RadioDiscovery.hpp"
// Portable single infrastructure station. No allocations or OS callbacks.
// All lengths exclude FCS. Legacy rates are negotiated; no HT/AMPDU is
// advertised until its receive/reorder contract is implemented.
namespace Ath9k { namespace Station {
inline uint16_t le16(const uint8_t *p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline void put16(uint8_t *p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
inline void copy(uint8_t *a,const uint8_t *b,size_t n){for(size_t i=0;i<n;++i)a[i]=b[i];}
inline bool equal(const uint8_t *a,const uint8_t *b,size_t n){for(size_t i=0;i<n;++i)if(a[i]!=b[i])return false;return true;}
inline bool unicast(const uint8_t *m){uint8_t v=0;for(unsigned i=0;i<6;++i)v|=m[i];return v&&!(m[0]&1U);}
constexpr uint8_t kHTMembershipSelector=0xff; // Basic bit plus HT PHY selector 127.
struct Config {
    int8_t secondary=0;
    uint8_t dfsPower=0;
    uint8_t mac[6]={},bssid[6]={},ssid[32]={},ssidLength=0,channel=1;
    uint8_t htRXStreams=2;
    bool htShortGI=true;
    uint8_t htTXStreams=0;bool htSGI40=false,htLDPC=false,htSTBC=false;
    void setHTProfile(Ath9kHTProfile p){
        htRXStreams=p.streams;htTXStreams=p.txStreams;htShortGI=p.shortGI;
        htSGI40=p.shortGI40;htAMPDUParameters=p.ampdu;htLDPC=p.rxLDPC;htSTBC=p.rxSTBC;
    }
    Ath9kHTProfile htProfile()const{
        return {htRXStreams,uint8_t(htShortGI),htAMPDUParameters,htTXStreams?htTXStreams:htRXStreams,
            uint8_t(htTXStreams?htSGI40:htShortGI),uint8_t(htLDPC),uint8_t(htSTBC)};
    }
    uint8_t htAMPDUParameters=ATH9K_HT_AMPDU_PARAMETERS;
    bool enabled=false,secure=false,htEnabled=true,powerSave=false,uapsd=false,amsduEnabled=false,hardwareCCMP=false,hardwareRXCCMP=false,externalMLME=false;
    bool allowTKIPGroup=false,externalSAE=false;
};
// External association frames can come from an older userspace backend.
// Reject unsupported RX claims before TX, without rewriting the SME's IEs.
inline bool validAssociationHT(const Config &cfg,const uint8_t *frame,size_t n){
    if(!frame||!n||(frame[0]!=0&&frame[0]!=0x20))return false;
    size_t pos=frame[0]?34U:28U;
    if(n<pos)return false;
    bool seen=false;
    while(pos<n){
        if(n-pos<2)return false;
        const unsigned id=frame[pos],size=frame[pos+1];pos+=2;
        if(size>n-pos)return false;
        if(id==45){
            if(seen||size!=26||!cfg.htEnabled||!cfg.htRXStreams||cfg.htRXStreams>3)return false;
            seen=true;
            const auto *ht=frame+pos;
            const auto profile=cfg.htProfile();
            const auto cap=le16(ht);
            uint8_t mcs[16];Ath9kHTMCS(mcs,profile);
            if((ht[15]&0x1fU)!=mcs[12]&&(ht[15]||profile.streams!=profile.txStreams))return false;
            if((cap&~Ath9kHTCapability(profile,cfg.secondary!=0))||((cap&0x40U)&&!(cap&2U)))return false;
            if((ht[2]&3U)>(profile.ampdu&3U)||(ht[2]&0x1cU)<(profile.ampdu&0x1cU))return false;
            // The RX MCS bitmask occupies the first ten octets, followed
            // by the supported rate and TX parameters.
            for(unsigned i=profile.streams;i<10;++i)if(ht[3+i])return false;
        }
        pos+=size;
    }
    return true;
}
enum class Phase:uint8_t{Disabled,Searching,Authenticating,Associating,Associated,Backoff};
inline const char *name(Phase s){switch(s){case Phase::Disabled:return "disabled";case Phase::Searching:return "searching";
case Phase::Authenticating:return "authenticating";case Phase::Associating:return "associating";
case Phase::Associated:return "associated";case Phase::Backoff:return "backoff";}return "unknown";}
struct State {
    Config config;Phase phase=Phase::Disabled;
    uint16_t sequence=0,aid=0,status=0,reason=0;
    uint8_t rates[12]={},rateCount=0,txRate=0x1b,dataRate=0x1b,rateSuccesses=0;
    uint16_t capability=0,beaconIntervalTU=100;
    bool erpProtection=false,barkerPreamble=false;
    HT20::Peer htPeer;bool htRequested=false,htActive=false,ht40Active=false,htRejected=false,htRequired=false;
    bool wmmRequested=false,wmmActive=false,uapsdRequested=false;
    // HT Notify Channel Width affects transmissions to the AP only. Keep
    // the negotiated operating channel and the receiver's width unchanged.
    bool peer20Only=false;
    bool txWide()const{return ht40Active&&!peer20Only;}
    bool notifyWidth(const uint8_t *p,size_t n){
        if(!p||n!=27||phase!=Phase::Associated||!htActive||p[0]!=0xd0||
           (p[1]&0xc7U)||(p[22]&15U)||!equal(p+4,config.mac,6)||
           !equal(p+10,config.bssid,6)||!equal(p+16,config.bssid,6)||
           p[24]!=7||p[25]!=0||p[26]>1)return false;
        peer20Only=!p[26];return true;
    }
    bool qosActive()const{return wmmActive||htActive;}
    uint16_t dataSequence[16]={};
    bool shortPreamble()const{return (capability&0x20U)&&!barkerPreamble;}
    uint64_t beaconTimeoutMs()const{const uint64_t v=uint64_t(beaconIntervalTU)*1024U*100U/1000U;return v<1000?1000:v>10000?10000:v;}
    uint8_t rsn[257]={};size_t rsnLength=0;
    AthSecurity::GroupCipher groupCipher=AthSecurity::GroupCipher::Unsupported;
    unsigned attempts=0;uint64_t deadline=0,lastBeacon=0,lastProtectedRX=0;
    uint64_t lastBeaconFrame=0,lastProbeResponse=0;
    bool pendingAuth=false,pendingAssoc=false;
    bool waitingComeback=false;
    void honorComeback(uint64_t &outer)const{
        // Include a bounded allowance for the response and key exchange.
        if(waitingComeback&&phase==Phase::Associating&&!config.externalMLME&&outer&&outer<deadline+5000)
            outer=deadline+5000;
    }
    bool pendingProbe=false;unsigned probeAttempts=0;uint64_t probeDeadline=0;
    uint64_t probeRequests=0,probeACKed=0,probeWithoutACK=0,probeResponses=0;
    uint64_t management=0,data=0,duplicates=0,reconnects=0,rejected=0;
    uint16_t lastSequence[17]={};bool sequenceSeen[17]={};
    bool configure(const Config &c) {
        if (!unicast(c.mac)||!unicast(c.bssid)||!c.ssidLength||c.ssidLength>32||
            !ChannelSpec{c.channel,c.secondary}.valid()) return false;
        *this=State();
        config=c;
        if(c.channel>Ath9kChannels2GHz)txRate=dataRate=0x0b;
        phase=c.enabled?Phase::Searching:Phase::Disabled;
        return true;
    }
    void disable(){waitingComeback=false;peer20Only=false;wmmActive=htActive=ht40Active=false;phase=Phase::Disabled;pendingAuth=pendingAssoc=pendingProbe=false;aid=0;probeAttempts=0;lastProtectedRX=0;}
    void enable(){peer20Only=false;waitingComeback=false;if(config.enabled){wmmActive=wmmRequested=htActive=ht40Active=htRequested=htRejected=htRequired=false;pendingProbe=false;probeAttempts=0;for(auto &s:dataSequence)s=0;phase=Phase::Searching;attempts=0;aid=0;for(auto &v:sequenceSeen)v=false;}}
    void lost(uint64_t now,uint16_t why){peer20Only=false;wmmActive=htActive=ht40Active=false;reason=why;aid=0;phase=Phase::Backoff;deadline=now+1000;
        waitingComeback=false;pendingAuth=pendingAssoc=pendingProbe=false;probeAttempts=0;lastProtectedRX=0;++reconnects;for(auto &v:sequenceSeen)v=false;}
    void protectedPeerRX(uint64_t now){
        if(phase!=Phase::Associated)return;
        lastProtectedRX=now;pendingProbe=false;probeAttempts=0;probeDeadline=0;
    }
    uint64_t lastPeerActivity() const {
        return lastBeacon>lastProtectedRX?lastBeacon:lastProtectedRX;
    }
    bool peerTimedOut(uint64_t now) const {
        const auto last=lastPeerActivity();
        return phase==Phase::Associated&&now>=last&&now-last>beaconTimeoutMs();
    }
    void tick(uint64_t now) {
        // A valid beacon, Probe Response or pairwise-protected frame proves
        // peer activity. Keep the beacon timestamp separate for TIM/DTIM.
        const auto lastActivity=lastPeerActivity();
        if(phase==Phase::Associated&&now>=lastActivity){
            const auto silence=now-lastActivity;
            if(silence>beaconTimeoutMs())lost(now,4);
            else if(silence>=beaconTimeoutMs()/2&&probeAttempts<3&&!pendingProbe&&
                    (!probeAttempts||now>=probeDeadline))pendingProbe=true;
        }
        if(phase==Phase::Backoff && now>=deadline){phase=Phase::Searching;attempts=0;}
        if(!config.externalMLME&&(phase==Phase::Authenticating||phase==Phase::Associating)&&now>=deadline){
            waitingComeback=false;
            if(attempts>=3){lost(now,15);return;}
            if(phase==Phase::Authenticating)pendingAuth=true;else pendingAssoc=true;
        }
    }
    bool beacon(const uint8_t *p,size_t n,uint64_t now) {
        if(!p||n<36||((p[0]&0xfcU)!=0x80U&&(p[0]&0xfcU)!=0x50U)||
           !equal(p+10,config.bssid,6)||!equal(p+16,config.bssid,6)||
           (le16(p)&0x430fU))return false;
        const bool band5=config.channel>Ath9kChannels2GHz;
        // Non-HT 5 GHz beacons can omit both DS Parameters and HT Operation.
        bool ssid=false,ssidSeen=false,channel=band5,dsSeen=false,erpSeen=false;
        uint8_t erp=0,candidate[12]={},count=0;
        bool requiresHT=false,requiresH2E=false,rsnxeSeen=false,h2e=false;
        const uint8_t *rsnIE=nullptr;size_t rsnSize=0;HT20::Peer htCandidate;
        for(size_t at=36;at<n;){if(n-at<2)return false;uint8_t id=p[at++],len=p[at++];if(len>n-at)return false;
            if(id==244){
                if(rsnxeSeen||!len||(p[at]&15U)+1U!=len)return false;
                rsnxeSeen=true;h2e=(p[at]&0x20U)!=0;
            }
            if(id==45&&!htCandidate.capabilities(p+at,len))return false;
            if(id==61&&!htCandidate.htOperation(p+at,len,config.channel))return false;
            if(id==221&&!htCandidate.parameters(p+at,len))return false;
            if(id==42){if(len!=1||erpSeen)return false;erpSeen=true;erp=p[at];}
            if(id==48){if(rsnIE)return false;rsnIE=p+at-2;rsnSize=size_t(len)+2;}
            if(id==0){
                if(ssidSeen||len>32)return false;
                ssidSeen=true;
                bool hidden=len==0;uint8_t any=0;for(unsigned i=0;i<len;++i)any|=p[at+i];
                hidden=hidden||!any;ssid=hidden||(len==config.ssidLength&&equal(p+at,config.ssid,len));
            }
            if(id==3){if(dsSeen||len!=1||p[at]!=config.channel)return false;dsSeen=true;channel=true;}
            if(id==61)channel=true;
            if(id==1||id==50)for(unsigned i=0;i<len;++i){
                if(p[at+i]==kHTMembershipSelector){requiresHT=true;continue;}
                // A basic membership selector is not a PHY bitrate. SAE and
                // PMF are still negotiated and verified by the external SME.
                if(p[at+i]==0xfbU){requiresH2E=true;continue;}
                const uint8_t r=p[at+i]&127U;bool supported=false;
                for(unsigned j=0;j<LegacyTXPolicy::count;++j)
                    if(r==LegacyTXPolicy::values[j]&&(!band5||!LegacyTXPolicy::cck(LegacyTXPolicy::codes[j])))
                        supported=true;
                if((p[at+i]&128U)&&!supported)return false;
                if(supported&&count<12)candidate[count++]=p[at+i];
            }
            at+=len;
        }
        const bool canUseHT=config.htEnabled&&htCandidate.ready()&&(requiresHT||!htRejected);
        if(!ssid||!channel||!count||(requiresHT&&!canUseHT))return false;
        const uint16_t cap=le16(p+34);
        if(requiresH2E){
            constexpr uint32_t saeWithPMF=64U|256U;
            if(!config.externalMLME||!config.secure||!config.externalSAE||!h2e||!rsnIE||
               (RadioDiscovery::securityElements(rsnIE+2,rsnSize-2,false)&saeWithPMF)!=saeWithPMF){
                ++rejected;return false;
            }
        }
        const bool nativeWPA2=config.secure&&!config.externalMLME;
        const auto group=nativeWPA2?AthSecurity::selectWPA2Group(rsnIE,rsnSize,config.allowTKIPGroup):
            AthSecurity::GroupCipher::Unsupported;
        const bool groupChanged=config.allowTKIPGroup&&phase!=Phase::Searching&&groupCipher!=group;
        // Privacy bit means encryption required. Never claim open association
        // or leak Ethernet packets to an encrypted AP.
        if(!(cap&1U)||bool(cap&0x10U)!=config.secure||
            (config.secure&&!rsnIE)||(nativeWPA2&&(group==AthSecurity::GroupCipher::Unsupported||groupChanged))){++rejected;return false;}
        lastBeacon=now;pendingProbe=false;probeAttempts=0;probeDeadline=0;capability=cap;
        if((p[0]&0xfcU)==0x80U)lastBeaconFrame=now;
        beaconIntervalTU=le16(p+32);if(!beaconIntervalTU)beaconIntervalTU=100;
        erpProtection=!band5&&erpSeen&&(erp&2U);barkerPreamble=!band5&&erpSeen&&(erp&4U);
        if(htActive&&htCandidate.ready())htPeer.protection=htCandidate.protection;
        if(qosActive()&&htCandidate.wmm){
            htPeer.cwMin=htCandidate.cwMin;
            htPeer.cwMax=htCandidate.cwMax;htPeer.aifs=htCandidate.aifs;htPeer.paramSet=htCandidate.paramSet;
            for(unsigned i=0;i<4;++i)htPeer.ac[i]=htCandidate.ac[i];
        }
        if(phase==Phase::Searching||(config.externalMLME&&!rateCount&&(phase==Phase::Authenticating||phase==Phase::Associating))){
            htPeer=htCandidate;wmmRequested=htCandidate.wmm;
            uapsdRequested=config.powerSave&&config.uapsd&&wmmRequested&&htCandidate.uapsd&&!config.externalMLME;
            htRequested=canUseHT;htRequired=requiresHT;
            groupCipher=group;rsnLength=rsnSize;if(rsnSize)copy(rsn,rsnIE,rsnSize);
            capability=cap;rateCount=count;copy(rates,candidate,count);
            // Pick the lowest supported basic rate; 6 Mbps is not universal
            // on a CCK-only BSS that omits 1 Mbps.
            const uint8_t values[]={2,4,11,12,18,22,24,36,48,72,96,108};
            const uint8_t codes[]={0x1b,0x1a,0x19,0x0b,0x0f,0x18,0x0a,0x0e,0x09,0x0d,0x08,0x0c};
            bool selected=false;
            for(unsigned basic=0;basic<2&&!selected;++basic)for(unsigned j=0;j<12&&!selected;++j)
                for(unsigned i=0;i<count;++i)if((rates[i]&127U)==values[j]&&(!basic?(rates[i]&128U):true)){
                    txRate=dataRate=codes[j];selected=true;break;}
            if(!config.externalMLME){phase=Phase::Authenticating;pendingAuth=true;}attempts=0;}
        return true;
    }
    bool managementFrame(const uint8_t *p,size_t n,uint64_t now) {
        if(!p||n<24||(p[0]&0x0fU)||!equal(p+4,config.mac,6)||!equal(p+10,config.bssid,6)||
            !equal(p+16,config.bssid,6)||(p[1]&0x43U))return false;
        ++management;const uint8_t subtype=p[0]&0xf0U;
        if(subtype==0x50&&phase==Phase::Associated){
            if(!beacon(p,n,now))return false;
            lastProbeResponse=now;++probeResponses;return true;
        }
        if(subtype==0xb0&&phase==Phase::Authenticating&&n>=30&&le16(p+24)==0&&le16(p+26)==2){
            status=le16(p+28);if(status){lost(now,status);return false;}
            phase=Phase::Associating;pendingAuth=false;pendingAssoc=true;attempts=0;return true;
        }
        const bool associationResponse=subtype==0x10||(config.externalMLME&&subtype==0x30);
        if(associationResponse&&phase==Phase::Associating&&n>=30){
            status=le16(p+26);const uint16_t assigned=le16(p+28)&0x3fffU;
            if(!config.externalMLME&&waitingComeback)return false;
            if(!config.externalMLME&&status==30){
                uint32_t tu=0;
                if(!Ath9kAssociationComebackInterval(p+30,n-30,tu)){
                    lost(now,status);return false;
                }
                // Retry the association, keeping the original HT negotiation.
                // A duplicate response cannot extend a pending deadline.
                waitingComeback=true;pendingAssoc=false;
                deadline=now+(tu?((uint64_t(tu)*1024+999)/1000):1);
                return false;
            }
            if(status||!assigned||assigned>2007){if((status==10||status==18)&&htRequested&&!htRequired)htRejected=true;lost(now,status?status:1);return false;}
            peer20Only=false;wmmActive=htActive=ht40Active=false;
            if(htRequested||wmmRequested){HT20::Peer accepted;accepted.operation=htPeer.operation;accepted.protection=htPeer.protection;accepted.secondary=htPeer.secondary;accepted.operationWide=htPeer.operationWide;
                for(size_t at=30;at<n;){if(n-at<2)return false;const auto id=p[at++],length=p[at++];if(length>n-at)return false;
                    if(id==45&&!accepted.capabilities(p+at,length))return false;
                    if(id==221&&!accepted.parameters(p+at,length))return false;
                    if(id==61){HT20::Peer operation;if(!operation.htOperation(p+at,length,config.channel))return false;accepted.operation=true;accepted.protection=operation.protection;accepted.secondary=operation.secondary;accepted.operationWide=operation.operationWide;}
                    at+=length;
                }
                htActive=htRequested&&accepted.ready();wmmActive=wmmRequested&&accepted.wmm;
                if(htActive||wmmActive)htPeer=accepted;
                ht40Active=htActive&&config.secondary&&accepted.wide&&accepted.operationWide&&accepted.secondary==config.secondary&&!accepted.intolerant;
            }
            if(htRequired&&!htActive){lost(now,1);return false;}
            aid=assigned;phase=Phase::Associated;lastBeacon=now;lastProtectedRX=0;pendingAssoc=false;attempts=0;return true;
        }
        if((subtype==0xc0||subtype==0xa0)&&n>=26){lost(now,le16(p+24));return true;}
        return false;
    }
    void rateFeedback(bool ack,uint8_t retries){
        const uint8_t values[]={2,4,11,12,18,22,24,36,48,72,96,108};
        const uint8_t codes[]={0x1b,0x1a,0x19,0x0b,0x0f,0x18,0x0a,0x0e,0x09,0x0d,0x08,0x0c};
        int current=0;for(unsigned i=0;i<12;++i)if(codes[i]==dataRate)current=int(i);
        const bool lower=!ack||retries>=4;
        if(!lower){if(retries>1){rateSuccesses=0;return;}if(++rateSuccesses<8)return;}
        rateSuccesses=0;
        for(int j=current+(lower?-1:1);j>=0&&j<12;j+=lower?-1:1)
            for(unsigned i=0;i<rateCount;++i)if((rates[i]&127U)==values[j]){dataRate=codes[j];return;}
    }
    size_t header(uint8_t *out,size_t capacity,uint16_t fc) {
        if(capacity<24)return 0;
        for(unsigned i=0;i<24;++i)out[i]=0;
        put16(out,fc);copy(out+4,config.bssid,6);copy(out+10,config.mac,6);copy(out+16,config.bssid,6);
        put16(out+22,uint16_t((sequence++&4095U)<<4));return 24;
    }
    size_t buildAPProbe(uint8_t *out,size_t cap) {
        if(!out||cap<96||!pendingProbe||phase!=Phase::Associated)return 0;
        size_t n=header(out,cap,0x40);out[n++]=0;out[n++]=config.ssidLength;
        copy(out+n,config.ssid,config.ssidLength);n+=config.ssidLength;
        out[n++]=1;out[n++]=rateCount>8?8:rateCount;copy(out+n,rates,out[n-1]);n+=out[n-1];
        if(rateCount>8){out[n++]=50;out[n++]=rateCount-8;copy(out+n,rates+8,rateCount-8);n+=rateCount-8;}
        return n;
    }
    void probeSubmitted(uint64_t now) {
        pendingProbe=false;++probeAttempts;++probeRequests;probeDeadline=now+250;
    }
    size_t nextManagement(uint8_t *out,size_t cap,uint64_t now,bool includeProbe=true) {
        if(config.externalMLME&&phase!=Phase::Associated)return 0;
        if(includeProbe&&!Ath9kChannelIsDFS(config.channel)){const auto n=buildAPProbe(out,cap);if(n){probeSubmitted(now);return n;}}
        if(!out||cap<128||(!pendingAuth&&!pendingAssoc))return 0;
        const bool auth=pendingAuth;
        const size_t required=28U+(config.dfsPower?8U:0U)+2U+config.ssidLength+2U+rateCount+(rateCount>8?2U:0U)+
            (config.secure?sizeof(AthSecurity::stationRSN):0U)+(htRequested?40U:wmmRequested?9U:0U);
        if(!auth&&cap<required)return 0;
        size_t n=header(out,cap,auth?0xb0:0);
        if(auth){put16(out+n,0);put16(out+n+2,1);put16(out+n+4,0);n+=6;pendingAuth=false;}
        else {put16(out+n,uint16_t(1U|(capability&0x420U)|(config.dfsPower?0x100U:0U)|(config.secure?0x10U:0)));put16(out+n+2,10);n+=4;
            out[n++]=0;out[n++]=config.ssidLength;copy(out+n,config.ssid,config.ssidLength);n+=config.ssidLength;
            out[n++]=1;out[n++]=rateCount>8?8:rateCount;copy(out+n,rates,out[n-1]);n+=out[n-1];
            if(rateCount>8){out[n++]=50;out[n++]=rateCount-8;copy(out+n,rates+8,rateCount-8);n+=rateCount-8;}
            if(config.dfsPower){
                out[n++]=33;out[n++]=2;out[n++]=0;out[n++]=config.dfsPower/2;
                out[n++]=36;out[n++]=2;out[n++]=config.channel;out[n++]=1;
            }
            if(config.secure){
                const auto selected=config.allowTKIPGroup?groupCipher:AthSecurity::GroupCipher::CCMP;
                AthSecurity::writeStationRSN(out+n,selected);n+=sizeof(AthSecurity::stationRSN);
            }
            if(htRequested){const auto extra=Ath9kHTElements(out+n,cap-n,config.secondary!=0,config.htProfile());if(!extra||cap-n-extra<3)return 0;
                if(uapsdRequested)out[n+8]=0x2f; // All ACs, up to two frames per service period.
                n+=extra;
                out[n++]=127;out[n++]=1;out[n++]=1;}
            else if(wmmRequested){const auto extra=HT20::wmmElement(out+n,cap-n);if(!extra)return 0;if(uapsdRequested)out[n+8]=0x2f;n+=extra;}
            pendingAssoc=false;
        }
        ++attempts;deadline=now+1000;return n;
    }
    size_t encapsulate(const uint8_t *ether,size_t n,uint8_t *out,size_t cap) {
        const bool qos=qosActive()&&ether&&n>=14&&!(ether[12]==0x88&&ether[13]==0x8e);
        if(phase!=Phase::Associated||!ether||n<14||n>1514||cap<n+(qos?20:18)||
            !equal(ether+6,config.mac,6)||(ether[12]<6))return 0;
        size_t h=header(out,cap,qos?0x0188:0x0108);copy(out+16,ether,6);
        if(qos){const uint8_t tid=WMM::permittedTID(WMM::classify(ether,n),htPeer.ac);
            if(tid>=8)return 0;
            put16(out+22,uint16_t((dataSequence[tid]++&4095U)<<4));out[24]=tid;out[25]=0;h=26;}
        const uint8_t snap[]={0xaa,0xaa,3,0,0,0};copy(out+h,snap,6);copy(out+h+6,ether+12,n-12);
        const uint16_t ack=LegacyTXPolicy::ackDuration(rates,rateCount,dataRate,shortPreamble());put16(out+2,ack);return n+(qos?20:18);
    }
    size_t decapsulate(const uint8_t *p,size_t n,uint8_t *ether,size_t cap) {
        if(phase!=Phase::Associated||!p||n<32||(p[0]&0x0cU)!=8||
            (p[1]&0x47U)!=2||!equal(p+10,config.bssid,6)||
            (!(p[4]&1U)&&!equal(p+4,config.mac,6)))return 0;
        const bool qos=(p[0]&0x80U)!=0;size_t h=qos?26:24;
        if(n<h+8||(p[0]&0x40U)||(le16(p+22)&15U)||(qos&&(p[24]&0x80U)))return 0;
        const unsigned tid=qos?(p[24]&15U):16;const uint16_t seq=le16(p+22)>>4;
        if((p[1]&8U)&&sequenceSeen[tid]&&lastSequence[tid]==seq){++duplicates;return 0;}
        const uint8_t snap[]={0xaa,0xaa,3,0,0,0};
        if(!equal(p+h,snap,6))return 0;
        const size_t length=n-h-8+14;if(length>cap||length>1514)return 0;
        copy(ether,p+4,6);copy(ether+6,p+16,6);copy(ether+12,p+h+6,n-h-6);
        lastSequence[tid]=seq;sequenceSeen[tid]=true;++data;return length;
    }
};
} }
