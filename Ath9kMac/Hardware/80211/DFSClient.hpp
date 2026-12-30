#pragma once
#include "RadioDiscovery.hpp"

// NO-IR remains a property of the channel. This state belongs to one
// station, one AP and one tune. A scan result alone never starts TX.
namespace Ath9k { namespace DFSClient {
// Optional receive-only observation during a targeted passive scan.
// Diagnostic only. No transition grants permission to initiate radiation.
struct Observation {
    enum Result:uint8_t { Idle, Listening, Completed, Interrupted, Radar };
    Result state=Idle;
    uint32_t generation=0;
    unsigned channel=0;
    uint64_t started=0,last=0;
    static constexpr uint64_t duration=600000;
    void start(unsigned ch,uint32_t epoch,uint64_t t){
        channel=ch;generation=epoch;started=last=t;state=Listening;
    }
    void interrupt(){if(state==Listening)state=Interrupted;}
    void radar(){if(state==Listening)state=Radar;}
    void tick(unsigned ch,uint32_t epoch,uint64_t t,bool valid){
        if(state!=Listening)return;
        if(!valid||channel!=ch||epoch!=generation||t<last||t-last>1000){interrupt();return;}
        last=t;
        if(t-started>=duration)state=Completed;
    }
};
struct Guard {
    uint64_t unavailableUntil[Ath9kChannels5GHz]={};
    uint64_t deadline=0;
    uint8_t home=0,power=0;
    bool heard=false;
    const char *stopReason=nullptr;
    uint32_t stops=0;

    void reset(){
        deadline=0;home=power=0;heard=false;stopReason=nullptr;
        // Keep non-occupancy times across channel resets and reconnects.
    }
    void tune(uint8_t channel,uint8_t limit,uint64_t now){
        reset();
        if(!Ath9kChannelIsDFS(channel))return;
        home=channel;power=limit;deadline=now+3000;
    }
    bool clear(unsigned channel,uint64_t now)const{
        const int index=Ath9kChannelIndex5GHz(channel);
        return index>=0&&Ath9kChannelIsDFS(channel)&&now>=unavailableUntil[index];
    }
    void vacate(unsigned channel,uint64_t now,const char *reason,bool radar){
        const int index=Ath9kChannelIndex5GHz(channel);
        if(index<0||!Ath9kChannelIsDFS(channel))return;
        if(radar){
            const auto until=now>UINT64_MAX-1800000U?UINT64_MAX:now+1800000U;
            if(until>unavailableUntil[index])unavailableUntil[index]=until;
        }
        if(home==channel&&!stopReason){stopReason=reason;heard=false;++stops;}
    }
    bool candidate(const Ath9kControlBSS &b,uint64_t now)const{
        const int slot=Ath9kChannelIndex5GHz(b.channel);
        return slot>=0&&b.seenMs>=unavailableUntil[slot]&&
            (b.flags&Ath9kBSSDFSClient)&&b.ssidLength&&b.ssidLength<=sizeof(b.ssid)&&
            clear(b.channel,now)&&now>=b.seenMs&&now-b.seenMs<=30000;
    }
    bool matches(const Ath9kControlBSS &b,unsigned channel,const uint8_t *mac,
                 const uint8_t *name,unsigned length)const{
        return b.channel==channel&&length&&length<=32&&length==b.ssidLength&&
            RadioDiscovery::same(b.bssid,mac,6)&&RadioDiscovery::same(b.ssid,name,length);
    }
    bool live(uint64_t t)const{return !home||(heard&&!stopReason&&t<deadline);}
    bool expired(uint64_t t)const{return home&&(stopReason||t>=deadline);}
    bool renew(uint64_t now){
        if(!home||expired(now)||!clear(home,now))return false;
        heard=true;deadline=now+1000;
        return true;
    }
};
}}
