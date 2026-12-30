#pragma once
#include "ChannelSpec.hpp"
#include "BeaconParser.hpp"
#include "WPA2Security.hpp"
#include "../../../Shared/Ath9kControlABI.h"

namespace Ath9k { namespace RadioDiscovery {
// Linux common_recv.c uses ah->noise + rs_rssi, with -95 dBm as the base
// noise (calib.c). Export an estimate using that base; do not relabel the
// descriptor's relative RSSI as dBm or feed this conversion into ANI.
inline int signalDbm(int rawRSSI){
    if(rawRSSI==-128)return -128; // ATH9K_RSSI_BAD: unknown signal.
    const int signal=-95+rawRSSI;
    return signal < -127 ? -127 : signal > 0 ? 0 : signal;
}
inline bool same(const uint8_t *a,const uint8_t *b,unsigned n){
    for(unsigned i=0;i<n;++i)if(a[i]!=b[i])return false;
    return true;
}
inline uint32_t cipherDetails(const uint8_t *suite,const uint8_t *oui){
    if(!same(suite,oui,3))return 0;
    switch(suite[3]){
    case 2:return Ath9kBSSTKIP;
    case 4:return Ath9kBSSCCMP;
    case 8:case 9:return Ath9kBSSGCMP;
    case 10:return Ath9kBSSCCMP256;
    default:return 0;
    }
}
// Describe what the AP advertises even when the supplicant cannot use it.
// The lower flags still require a compatible CCMP group and pairwise cipher.
inline uint32_t securityElements(const uint8_t *p,size_t n,bool wpa){
    const uint32_t protocol=wpa?Ath9kBSSWPA1:Ath9kBSSRSN;
    const uint32_t invalid=protocol|Ath9kBSSInvalidSecurityIE;
    if(n<18||AthSecurity::le16(p)!=1)return invalid;
    constexpr uint8_t rsnOUI[]={0,0x0f,0xac},wpaOUI[]={0,0x50,0xf2};
    const auto *oui=wpa?wpaOUI:rsnOUI;
    const auto group=cipherDetails(p+2,oui);
    size_t at=8;
    const unsigned pairCount=AthSecurity::le16(p+6);
    if(!pairCount||pairCount>(n-at)/4)return invalid;
    uint32_t pair=0;
    for(unsigned i=0;i<pairCount;++i,at+=4)pair|=cipherDetails(p+at,oui);
    if(n-at<2)return invalid;
    const unsigned akmCount=AthSecurity::le16(p+at);at+=2;
    if(!akmCount||akmCount>(n-at)/4)return invalid;
    if(wpa)return protocol|((group|pair)&Ath9kBSSTKIP);
    uint32_t details=protocol|group|pair,supported=0;
    for(unsigned i=0;i<akmCount;++i,at+=4){
        if(!same(p+at,oui,3))continue;
        switch(p[at+3]){
        case 1:case 5:supported|=128U;break;
        case 2:case 6:supported|=Ath9kBSSRSNPSK;break;
        case 3:supported|=128U|1024U;break;
        case 4:supported|=1024U|Ath9kBSSRSNPSK;break;
        case 8:supported|=64U;break;
        case 9:supported|=64U|1024U;break;
        case 11:case 12:details|=Ath9kBSSSuiteB;break;
        case 18:details|=Ath9kBSSOWE;break;
        default:break;
        }
    }
    if(n>at){
        if(n-at<2)return invalid;
        if(p[at]&0xc0U)supported|=256U;
        if(p[at]&0x40U)supported|=512U;
        at+=2;
        if(n>at){
            if(n-at<2)return invalid;
            const unsigned pmkids=AthSecurity::le16(p+at);at+=2;
            if(pmkids>(n-at)/16)return invalid;
            at+=16*pmkids;
            if(n>at&&n-at!=4)return invalid;
        }
    }
    if(group==Ath9kBSSCCMP)details|=Ath9kBSSRSNGroupCCMP;
    if(group==Ath9kBSSTKIP)details|=Ath9kBSSRSNGroupTKIP;
    if(pair&Ath9kBSSCCMP)details|=Ath9kBSSRSNPairwiseCCMP;
    if(pair&Ath9kBSSTKIP)details|=Ath9kBSSRSNPairwiseTKIP;
    return details|((group==Ath9kBSSCCMP&&(pair&Ath9kBSSCCMP))?supported:0U);
}
// Global operating classes with an unambiguous primary on supported
// 2.4/5 GHz channels. Local country classes require a regulatory mapping.
// A recognized class is never a substitute for permission to transmit.
inline bool operatingClass(uint8_t op,uint8_t ch){
    if(!Ath9kChannelBit(ch))return false;
    switch(op){
    case 81:return ch<=13;
    case 83:return ch<=9;
    case 84:return ch>=5&&ch<=13;
    case 115:return ch>=36&&ch<=48;
    case 116:return ch==36||ch==44;
    case 117:return ch==40||ch==48;
    case 118:return ch>=52&&ch<=64;
    case 119:return ch==52||ch==60;
    case 120:return ch==56||ch==64;
    case 121:return ch>=100&&ch<=140;
    case 122:return ch>=100&&ch<=132&&ch%8==4;
    case 123:return ch>=104&&ch<=136&&ch%8==0;
    case 124:return ch>=149&&ch<=161;
    case 125:return ch>=149&&ch<=165;
    case 126:return ch==149||ch==157;
    case 127:return ch==153||ch==161;
    default:return false;
    }
}
// Additional BSS power ceiling, in half dBm. A missing Country IE
// must leave the platform/EEPROM policy unchanged. Never enable a channel
// from an untrusted beacon, or apply a neighbor's constraint to another AP.
struct PowerHint {
    char country[2]={};
    uint8_t ceiling=255,above=255,below=255;
    enum : uint8_t { Country=1, Constraint=2, DTPC=4 };
    uint8_t sources=0;
    bool incomplete=false;
    // An incomplete update may tighten an active limit, never relax it.
    // In particular, a Country-only beacon cannot revoke a DTPC limit.
    bool replaces(uint8_t active)const{
        return sources&&!incomplete&&(sources&active)==active;
    }
    void retain(const PowerHint &old){
        if(!country[0]||!old.sameCountry(country)||replaces(old.sources))return;
        if(old.ceiling<ceiling)ceiling=old.ceiling;
        if(old.above<above)above=old.above;
        if(old.below<below)below=old.below;
        sources|=old.sources;
    }
    // A valid country triplet list constrains both halves of an HT40 channel.
    // Missing coverage permits the primary alone. Never adopt an AP's region.
    bool sameCountry(const char *locale)const{
        return country[0]&&country[0]==locale[0]&&country[1]==locale[1];
    }
    uint8_t forWidth(int secondary)const{
        const auto other=secondary>0?above:secondary<0?below:ceiling;
        return ceiling<other?ceiling:other;
    }
    void decode(const uint8_t *ie,unsigned length,uint8_t channel,unsigned reduction){
        if(!ie||length<6||(length&1U)||length%3==2||(length%3==1&&ie[length-1]))return;
        if(ie[0]<'A'||ie[0]>'Z'||ie[1]<'A'||ie[1]>'Z')return;
        const unsigned step=channel>14?4:1;
        uint8_t side[2]={255,255};
        for(unsigned at=3;at+2<length;at+=3){
            const unsigned first=ie[at],count=ie[at+1];
            if(!first||first>=201||!count||(first>14)!=(channel>14))continue;
            const int dbm=int(int8_t(ie[at+2]))-int(reduction);
            const unsigned limit=dbm>0?unsigned(dbm)*2U:0U;
            auto covered=[&](unsigned ch){return first<=ch&&(ch-first)%step==0&&(ch-first)/step<count;};
            if(covered(channel)&&limit<ceiling){country[0]=char(ie[0]);country[1]=char(ie[1]);ceiling=uint8_t(limit);}
            if(covered(channel+4U)&&limit<side[0])side[0]=uint8_t(limit);
            if(channel>4&&covered(channel-4U)&&limit<side[1])side[1]=uint8_t(limit);
        }
        if(country[0]){sources=Country;above=side[0]==255?0:side[0];below=side[1]==255?0:side[1];}
    }
};
struct Announcement {
    PowerHint power,nextPower;
    Ath9kControlBSS bss={};
    bool missingChannel=false,adjacent=false,channelDeclared=false,quietElement=false,invalidPower=false;
    bool csa=false,quiet=false,tim=false,multicast=false,hasHTOperation=false;
    uint8_t nextChannel=0,count=0,dtimCount=0,dtimPeriod=0,dtpc=255;
    // DTPC is a ceiling for this BSS, never a grant or a country selection.
    void constrainLocalPower(const char *locale){
        if(missingChannel||!locale)return;
        power.incomplete=invalidPower;
        if(dtpc==255)return;
        if(!power.country[0]||!power.sameCountry(locale)){
            const bool foreign=power.country[0]!=0;
            power=PowerHint();
            power.incomplete=foreign||invalidPower;
            power.country[0]=locale[0];power.country[1]=locale[1];
        }
        power.sources|=PowerHint::DTPC;
        if(dtpc<power.ceiling)power.ceiling=dtpc;
    }

};
// Apply TU conversion once to the whole countdown. Count 0 or 1 is due now.
inline uint64_t switchDelayMs(uint8_t count,uint16_t beaconTU){
    return count<2?0:((uint64_t(count-1)*beaconTU*1024U+999U)/1000U);
}
struct SwitchAction {
    uint8_t target=0,count=0;
    bool quiet=false,publicOnly=false;
    bool parse(const uint8_t *p,size_t size){
        if(!p||size<26||p[0]!=0xd0||(p[1]&0x87U)||(p[22]&15U)||p[25]!=4)return false;
        publicOnly=p[24]==4;
        bool seen=false;
        size_t at=26;
        if(publicOnly||p[24]==9){
            if(size<30||p[26]>1||!operatingClass(p[27],p[28]))return false;
            quiet=p[26]!=0;target=p[28];count=p[29];seen=true;at=30;
        }else if(p[24]!=0)return false;
        while(at<size){
            if(size-at<2)return false;
            const auto id=p[at++],len=p[at++];
            if(size-at<len)return false;
            if(id==37||id==60){
                if(seen||len!=(id==37?3:4)||p[at]>1)return false;
                target=p[at+len-2];count=p[at+len-1];quiet=p[at]!=0;seen=true;
                if(id==60&&!operatingClass(p[at+1],target))return false;
            }
            at+=len;
        }
        return seen&&Ath9kChannelBit(target);
    }
};
inline bool parse(const uint8_t *p,size_t n,uint8_t tuned,int rssi,uint64_t now,Announcement &out,bool allowTKIPGroup=false){
    out=Announcement();BeaconParser::Beacon beacon;
    if(BeaconParser::parse(p,n,beacon,true)!=BeaconParser::Result::Complete||
       !Ath9kChannelBit(tuned)||(beacon.bssid[0]&1U))return false;
    if((p[0]&0xfcU)==0x50U&&!same(p+10,beacon.bssid,6))return false;
    uint8_t any=0;for(auto b:beacon.bssid)any|=b;if(!any)return false;
    // Adjacent-channel reception must not mislabel a BSS or authorize retune.
    if(beacon.channelPresent&&beacon.channel!=tuned){out.adjacent=true;return false;}
    auto &b=out.bss;b.seenMs=now;b.channel=tuned;b.rssi=rssi;
    b.ssidLength=beacon.ssidLength;
    for(unsigned i=0;i<6;++i)b.bssid[i]=beacon.bssid[i];
    const bool privacy=(uint16_t(p[34])|(uint16_t(p[35])<<8))&0x10U;
    b.security=privacy?Ath9kUnsupportedSecurity:Ath9kOpen;
    const uint8_t *countryIE=nullptr;
    unsigned countryLength=0,reduction=0;
    bool constraint=false,ambiguous=false,invalidDTPC=false;
    bool ssid=false,rsn=false,wpa=false,csa=false,ecsa=false,tim=false,ds=false,ht=false,htOperation=false;
    for(size_t at=36;at<n;){
        const uint8_t id=p[at++],len=p[at++]; // BeaconParser checked all lengths.
        if(id==0){if(ssid)return false;ssid=true;for(unsigned i=0;i<len;++i)b.ssid[i]=p[at+i];}
        if(id==7){
            if(countryIE)ambiguous=true;
            countryIE=p+at;countryLength=len;
        }
        // Capability bits 8 (Spectrum Management) and 12 (Radio Measurement).
        if(id==32&&(p[35]&0x11U)){
            if(constraint||len!=1)ambiguous=true;
            else{constraint=true;reduction=p[at];}
        }
        if(id==150&&len>=4&&!p[at]&&p[at+1]==0x40&&p[at+2]==0x96&&!p[at+3]){
            if(len!=6||out.dtpc!=255)invalidDTPC=true;
            else out.dtpc=p[at+4]<128?uint8_t(p[at+4]*2U):0;
        }
        if(id==3){if(ds||len!=1)return false;ds=true;}
        if(id==48){if(rsn)return false;rsn=true;
            if(privacy)b.flags|=securityElements(p+at,len,false);
            const auto group=AthSecurity::selectWPA2Group(p+at-2,size_t(len)+2,allowTKIPGroup);
            b.security=privacy&&group!=AthSecurity::GroupCipher::Unsupported?Ath9kWPA2PSK:Ath9kUnsupportedSecurity;}
        constexpr uint8_t wpaTag[]={0,0x50,0xf2,1};
        if(privacy&&id==221&&len>=sizeof(wpaTag)&&same(p+at,wpaTag,sizeof(wpaTag))){
            wpa=true;b.flags|=securityElements(p+at+sizeof(wpaTag),len-sizeof(wpaTag),true);}
        if(id==45){if(ht||len!=26)return false;ht=true;b.flags|=1U;}
        if(id==61){if(htOperation||len!=22)return false;
            if(p[at]!=tuned){out.adjacent=true;return false;}htOperation=true;
            const auto offset=p[at+1]&3U;
            if((p[at+1]&4U)&&offset==1)b.flags|=Ath9kBSSHT40Plus;
            else if((p[at+1]&4U)&&offset==3)b.flags|=Ath9kBSSHT40Minus;}
        if(id==40)out.quietElement=true;
        if(id==37||id==60){
            const bool extended=id==60;
            bool &seen=extended?ecsa:csa;
            if(seen||len!=(extended?4U:3U)||p[at]>1)return false;
            seen=true;
            const auto target=p[at+len-2],count=p[at+len-1];
            if(extended&&!operatingClass(p[at+1],target))return false;
            if(out.csa&&(out.nextChannel!=target||out.count!=count||out.quiet!=bool(p[at])))return false;
            out.csa=true;out.quiet=p[at]!=0;out.nextChannel=target;out.count=count;
        }
        if(id==5){if(tim||len<4||!p[at+1]||p[at]>=p[at+1])return false;
            tim=true;out.tim=true;out.dtimCount=p[at];out.dtimPeriod=p[at+1];out.multicast=(p[at+2]&1U)!=0;}
        at+=len;
    }
    if(!ssid)return false;
    out.channelDeclared=ds||htOperation;out.hasHTOperation=htOperation;
    if(tuned<=Ath9kChannels2GHz&&!ds&&!htOperation){
        // RX frequency alone can be an adjacent-channel observation. Expose
        // the name and ciphers for display but do not use it for TX or CSA.
        out.missingChannel=true;b.flags|=Ath9kBSSChannelProvisional;
        out.csa=out.quiet=out.tim=false;out.nextChannel=out.count=0;
    }
    if(!ambiguous&&!out.missingChannel&&same(p+10,b.bssid,6))
        out.power.decode(countryIE,countryLength,tuned,reduction);
    // A CSA may name a channel in a different Country IE triplet.
    // This hint can only lower a limit, never authorize the destination.
    if(out.csa&&!ambiguous&&same(p+10,b.bssid,6)&&Ath9kChannelBit(out.nextChannel))
        out.nextPower.decode(countryIE,countryLength,out.nextChannel,reduction);
    if(constraint&&out.power.country[0])out.power.sources|=PowerHint::Constraint;
    if(constraint&&out.nextPower.country[0])out.nextPower.sources|=PowerHint::Constraint;
    if(invalidDTPC||!same(p+10,b.bssid,6))out.dtpc=255;
    // Preserve this diagnostic for DFS admission. A valid independent
    // limit is still enforceable on a non-DFS BSS.
    out.invalidPower=invalidDTPC||ambiguous||((countryIE||constraint)&&!out.power.country[0]);
    if(privacy&&!rsn&&!wpa)b.flags|=Ath9kBSSLegacyPrivacy;
    uint8_t visible=0;for(unsigned i=0;i<b.ssidLength;++i)visible|=b.ssid[i];
    if(!visible){b.ssidLength=0;b.flags|=2U;}
    return true;
}
// Native station only. Count independent beacon observations, not polls.
// A higher-level external SME owns FT, its credentials and its selection.
struct RoamGuard {
    uint8_t candidate[6]={};
    uint64_t lastSeen=0,firstSeen=0;
    unsigned candidateChannel=0;
    int lastSignal=0;
    unsigned observations=0;
    bool ready(const Ath9kControlBSS *b,int current,uint64_t now){
        if(!b||current<=-127||current>-72||b->rssi<current+10||
           now<b->seenMs||now-b->seenMs>1500){
            *this=RoamGuard();return false;
        }
        if(!observations||!same(candidate,b->bssid,6)||candidateChannel!=unsigned(b->channel)||
           b->seenMs<lastSeen||b->seenMs-lastSeen>1500||
           (b->seenMs!=lastSeen&&int(b->rssi)+8<lastSignal)){
            candidateChannel=b->channel;lastSignal=b->rssi;
            for(unsigned i=0;i<6;++i)candidate[i]=b->bssid[i];
            firstSeen=lastSeen=b->seenMs;observations=1;return false;
        }
        if(b->seenMs!=lastSeen){
            lastSignal=b->rssi;
            if(observations<3)++observations;
        }
        lastSeen=b->seenMs;
        return observations>=3&&lastSeen-firstSeen>=500;
    }
};
struct Cache {
    static constexpr unsigned capacity=ATH9K_CONTROL_MAX_BSS*ATH9K_CONTROL_PAGES;
    void page(Ath9kControlReply &out,unsigned index)const{
        out.networkCount=0;
        if(index>=ATH9K_CONTROL_PAGES)return;
        unsigned i=index*ATH9K_CONTROL_MAX_BSS;
        while(i<count&&out.networkCount<ATH9K_CONTROL_MAX_BSS)
            out.networks[out.networkCount++]=entries[i++];
        if(i<count)out.capabilities|=Ath9kCapMoreBSS;
    }
    Ath9kControlBSS entries[capacity]={};unsigned count=0;
    uint64_t evictions=0;
    uint64_t namedAt[capacity]={};
    void clear(){
        count=0;
        for(auto &e:entries)e=Ath9kControlBSS();
        for(auto &at:namedAt)at=0;
        for(auto &hint:power)hint=PowerHint();
        for(auto &at:powerAt)at=0;
    }
    bool provisional(const uint8_t *bssid,uint64_t now)const{
        for(unsigned i=0;i<count;++i){
            const auto &b=entries[i];
            if((b.flags&Ath9kBSSChannelProvisional)&&same(b.bssid,bssid,6)&&
               now>=b.seenMs&&now-b.seenMs<=30000)return true;
        }
        return false;
    }
    uint64_t powerAt[capacity]={};
    PowerHint power[capacity]={};
    unsigned cappedPower(const uint8_t *peer,uint8_t channel,const char *locale,uint64_t now,unsigned ceiling,
                         int secondary=0,uint8_t *sources=nullptr)const{
        for(unsigned i=0;i<count;++i){
            const auto &b=entries[i];const auto &limit=power[i];
            if(b.channel==channel&&!(b.flags&Ath9kBSSChannelProvisional)&&same(b.bssid,peer,6)&&
               b.seenMs<=now&&powerAt[i]<=now&&now-powerAt[i]<=30000&&limit.country[0]==locale[0]&&
               limit.country[1]==locale[1]){
                if(sources)*sources|=limit.sources;
                if(limit.forWidth(secondary)<ceiling)return limit.forWidth(secondary);
            }
        }
        return ceiling;
    }
    bool observe(const Ath9kControlBSS &b,unsigned *updatedSlot=nullptr,PowerHint hint=PowerHint()){
        unsigned slot=0;for(;slot<count;++slot)if(same(entries[slot].bssid,b.bssid,6))break;
        const bool existing=slot<count;
        const bool evicted=!existing&&count==capacity;
        if(updatedSlot)*updatedSlot=capacity;
        const bool tentative=b.flags&Ath9kBSSChannelProvisional;
        if(existing&&tentative&&entries[slot].seenMs<=b.seenMs&&b.seenMs-entries[slot].seenMs<=30000&&
           (!(entries[slot].flags&Ath9kBSSChannelProvisional)||entries[slot].rssi>b.rssi))return false;
        if(slot==count){if(count<capacity)++count;
            else{
                slot=0;
                for(unsigned i=1;i<count;++i){
                    const bool a=entries[i].flags&Ath9kBSSChannelProvisional;
                    const bool z=entries[slot].flags&Ath9kBSSChannelProvisional;
                    if(a!=z?a:entries[i].seenMs<entries[slot].seenMs)slot=i;
                }
                if(tentative&&!(entries[slot].flags&Ath9kBSSChannelProvisional))return false;
                ++evictions;
            }}
        if(updatedSlot)*updatedSlot=slot;
        // A missing or malformed IE must not erase or extend a valid
        // restriction. Never carry it across channel or BSSID changes.
        const bool reuse=existing&&entries[slot].channel==b.channel&&
            powerAt[slot]<=b.seenMs&&b.seenMs-powerAt[slot]<=30000;
        if(reuse)hint.retain(power[slot]);
        if(!reuse||hint.country[0]){
            power[slot]=hint;
            powerAt[slot]=b.seenMs;
        }
        // A subsequent hidden beacon must not immediately erase the name
        // learned from a directed Probe Response. Do not keep it alive forever
        // using hidden beacons, or carry it across channel/security changes.
        if(existing&&!((b.flags^entries[slot].flags)&Ath9kBSSChannelProvisional)&&!b.ssidLength&&entries[slot].ssidLength&&
           b.channel==entries[slot].channel&&b.security==entries[slot].security&&
           b.seenMs>=namedAt[slot]&&b.seenMs-namedAt[slot]<=30000){
            auto updated=b;updated.ssidLength=entries[slot].ssidLength;
            for(unsigned i=0;i<updated.ssidLength;++i)updated.ssid[i]=entries[slot].ssid[i];
            updated.flags&=~2U;entries[slot]=updated;
        }else{entries[slot]=b;namedAt[slot]=b.ssidLength?b.seenMs:0;}
        return evicted;
    }
    const Ath9kControlBSS *best(const Ath9kControlRequest &profile,uint64_t txMask,uint64_t now,bool afterLoss=false,const char *locale=nullptr)const{
        const Ath9kControlBSS *best=nullptr;
        for(unsigned i=0;i<count;++i){const auto &b=entries[i];
            if((b.flags&Ath9kBSSChannelProvisional)||!(txMask&Ath9kChannelBit(b.channel))||b.security!=profile.security||
               b.ssidLength!=profile.ssidLength||!same(b.ssid,profile.ssid,b.ssidLength)||
               now<b.seenMs||now-b.seenMs>30000)continue;
            if(afterLoss){
                if(same(b.bssid,profile.bssid,6)||b.rssi==-128||
                   (b.flags&(Ath9kBSSInvalidSecurityIE|Ath9kBSSLegacyPrivacy))||
                   Ath9kChannelIsDFS(b.channel))continue;
                if(locale&&(!profile.powerLimitTwiceDb||
                   (!power[i].ceiling&&powerAt[i]<=now&&now-powerAt[i]<=30000&&
                    power[i].country[0]==locale[0]&&power[i].country[1]==locale[1])))continue;
            }
            // Prefer a recent sighting over an older peak after link loss.
            const auto quality=[&](const Ath9kControlBSS &ap){
                return int(ap.rssi)-(afterLoss?int((now-ap.seenMs)/2000U):0);
            };
            if(!best||quality(b)>quality(*best))best=&b;
        }
        return best;
    }
};
inline bool validProfile(const Ath9kControlRequest &q,bool allow5GHz=false){
    if(q.version!=ATH9K_CONTROL_ABI||q.size!=sizeof(q)||q.ssidLength<1||q.ssidLength>32||
       !Ath9kChannelBit(q.channel)||(!allow5GHz&&q.channel>Ath9kChannels2GHz)||q.security>Ath9kWPA2PSK||q.flags&~127U||
       q.powerLimitTwiceDb<1||q.powerLimitTwiceDb>63||(q.bssid[0]&1U))return false;
    if((q.flags&(Ath9kHT40Plus|Ath9kHT40Minus))&&(!(q.flags&Ath9kHT20)||(q.flags&(Ath9kHT40Plus|Ath9kHT40Minus))==(Ath9kHT40Plus|Ath9kHT40Minus)))return false;
    const ChannelSpec spec{uint8_t(q.channel),int8_t(q.flags&Ath9kHT40Plus?1:q.flags&Ath9kHT40Minus?-1:0)};if(!spec.valid())return false;
    if((q.flags&Ath9kTXAMSDU)&&!(q.flags&Ath9kHT20))return false;
    uint8_t any=0;for(auto b:q.bssid)any|=b;if(!any)return false;
    if(q.security==Ath9kOpen)for(auto b:q.pmk)if(b)return false;
    for(auto r:q.reserved)if(r)return false;
    return true;
}
} }
