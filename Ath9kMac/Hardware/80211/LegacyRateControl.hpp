#pragma once
#include <stdint.h>
#include <stddef.h>
#include "LegacyTXPolicy.hpp"
// Bounded legacy-only sampling. Rates must come from the associated BSS.
// No HT flags, allocations, floating point or changes to PHY/calibration.
namespace Ath9k { namespace LegacyRateControl {
using LegacyTXPolicy::count;using LegacyTXPolicy::values;using LegacyTXPolicy::codes;
using LegacyTXPolicy::index;using LegacyTXPolicy::kbps;
inline uint32_t airtime(uint8_t code,uint16_t length){return LegacyTXPolicy::duration(code,uint16_t(length+4));}
struct Series {uint8_t rate=0,tries=0;};
struct Plan {
    Series series[4];
    uint8_t used=0,sgiSeries=0,wideSeries=0;
    bool probe=false,htVariants=false,stbc=false;
    uint16_t length=0;
    bool sgi(unsigned i)const{return sgiSeries&(1U<<i);}
    bool wide(unsigned i)const{return wideSeries&(1U<<i);}
};
struct Statistics {
    uint64_t attempts=0,successes=0,bytes=0,lastFeedbackMs=0;
    uint32_t windowAttempts=0,windowSuccesses=0,windows=0;uint16_t probability=1024,history=1024;bool stale=false;
};
struct State {
    uint16_t supported=0;uint8_t base=0,best=0,probeCursor=0,sinceProbe=0;
    uint64_t submitted=0,probes=0,probeACKs=0,fallbackACKs=0;
    Statistics stats[count];
    uint8_t peerRates[count]={},peerCount=0;bool shortPreamble=false;
    uint64_t windowStartMs=0,logicalMs=0;
    bool configure(const uint8_t *rates,unsigned n,uint8_t basic,bool shortPreamble=false){
        if(!rates||!n||n>count)return false;
        State next;next.peerCount=uint8_t(n);next.shortPreamble=shortPreamble;
        for(unsigned i=0;i<n;++i)next.peerRates[i]=rates[i];
        for(unsigned r=0;r<n;++r)for(unsigned i=0;i<count;++i)
            if((rates[r]&127U)==values[i])next.supported|=uint16_t(1U<<i);
        if(!next.supported)return false;
        int first=index(basic);
        if(first<0||!(next.supported&(1U<<first))){first=0;while(!(next.supported&(1U<<first)))++first;}
        next.base=next.best=uint8_t(first);next.probeCursor=uint8_t((first+1)%count);
        *this=next;return true;
    }
    uint32_t score(unsigned i,uint16_t length)const{
        const uint32_t usec=LegacyTXPolicy::duration(codes[i],uint16_t(length+4),shortPreamble)+LegacyTXPolicy::ackDuration(peerRates,peerCount,codes[i],shortPreamble)+50U;
        return uint32_t(uint64_t(length)*8U*stats[i].probability*1000U/usec);
    }
    uint8_t chooseBest(uint16_t length){
        best=base;uint32_t highest=score(base,length);
        for(unsigned i=base;i<count;++i)if((supported&(1U<<i))&&stats[i].successes>=2&&stats[i].probability>=256){
            const auto value=score(i,length);if(value>highest){highest=value;best=uint8_t(i);}
        }
        return codes[best];
    }
    static void commit(Statistics &s){
        if(!s.windowAttempts)return;
        const unsigned sample=1024U*s.windowSuccesses/s.windowAttempts;
        s.history=uint16_t(s.windows?(s.history+sample)/2U:sample);
        s.probability=s.history;++s.windows;s.windowAttempts=s.windowSuccesses=0;
    }
    void updateWindow(uint64_t now){
        if(!windowStartMs){windowStartMs=now;return;}
        if(now<windowStartMs||now-windowStartMs<100)return;
        for(auto &s:stats)commit(s);
        windowStartMs=now;
    }
    Plan select(uint16_t length,uint64_t now=0){
        if(now){updateWindow(now);for(auto &s:stats)if(s.attempts&&!s.stale&&now>=s.lastFeedbackMs&&now-s.lastFeedbackMs>=5000){
            // Expired evidence must be refreshed by probes after an idle or
            // changing channel, while lifetime counters remain intact.
            s.probability=s.history=s.probability>256?256:s.probability;s.stale=true;
        }}
        Plan p;if(!supported||length<24||length>2048)return p;
        (void)chooseBest(length);p.length=length;unsigned primary=best;
        ++submitted;++sinceProbe;
        const unsigned interval=submitted<=128?4:16;
        if(sinceProbe>=interval){
            sinceProbe=0;
            for(unsigned j=0;j<count;++j){const unsigned i=(probeCursor+j)%count;
                if(i>best&&(supported&(1U<<i))){primary=i;p.probe=true;probeCursor=uint8_t((i+1)%count);++probes;break;}}
        }
        if(stats[primary].stale){p.probe=true;++probes;}
        unsigned selected[4]={primary,0,0,0};p.used=1;
        unsigned previous=primary;
        while(p.used<3&&previous>base){
            int next=int(previous)-1;
            if(p.probe&&p.used==1&&best<primary)next=best;
            if(p.used==2){int reliable=-1;uint32_t highest=0;
                for(unsigned i=base+1;i<previous;++i)if((supported&(1U<<i))&&stats[i].successes>=2&&stats[i].probability>=768){
                    const auto value=score(i,length);if(value>highest){highest=value;reliable=int(i);}}
                if(reliable>=0)next=reliable;
            }
            while(next>int(base)&&!(supported&(1U<<next)))--next;
            if(next<=int(base))break;
            selected[p.used++]=unsigned(next);previous=unsigned(next);
        }
        if(selected[p.used-1]!=base)selected[p.used++]=base;
        for(unsigned j=0;j<p.used;++j){p.series[j].rate=codes[selected[j]];
            const unsigned ceiling=j==0&&stats[primary].stale?1:j+1==p.used?7-2*j:2;
            // Avoid reserving seven 12-ms attempts for one 1-Mbps packet.
            // Retain each fallback, bounded by both seven tries and airtime.
            const unsigned usec=LegacyTXPolicy::duration(codes[selected[j]],uint16_t(length+4),shortPreamble)+LegacyTXPolicy::ackDuration(peerRates,peerCount,codes[selected[j]],shortPreamble)+50U;
            unsigned budget=usec?6000U/usec:1U;if(!budget)budget=1;
            p.series[j].tries=uint8_t(budget<ceiling?budget:ceiling);
        }
        return p;
    }
    bool feedback(const Plan &p,uint8_t final,bool ack,uint8_t retries,uint64_t now=0){
        if(!p.used||p.used>4||final>=p.used)return false;
        if(!now)now=++logicalMs;
        updateWindow(now);
        for(unsigned j=0;j<=final;++j){
            const int i=index(p.series[j].rate);
            if(i<0||!(supported&(1U<<i))||!p.series[j].tries)return false;
        }
        for(unsigned j=0;j<=final;++j){
            const unsigned i=unsigned(index(p.series[j].rate));auto &s=stats[i];
            unsigned attempts=j<final?p.series[j].tries:unsigned(retries)+1U;
            if(attempts>p.series[j].tries)attempts=p.series[j].tries;
            const bool success=ack&&j==final;
            s.attempts+=attempts;s.windowAttempts+=attempts;s.lastFeedbackMs=now;s.stale=false;
            if(success){++s.successes;++s.windowSuccesses;s.bytes+=p.length;}
            // Aggregate successes / ATTEMPTS, never average a probability
            // per completed packet (which overweights first-attempt ACKs).
            const unsigned sample=1024U*s.windowSuccesses/s.windowAttempts;
            s.probability=uint16_t(s.windows?(s.history+sample)/2U:sample);
            if(s.windowAttempts>=32)commit(s);
        }
        if(p.probe&&ack&&final==0)++probeACKs;
        if(ack&&final)++fallbackACKs;
        (void)chooseBest(p.length);return true;
    }
};
} }
