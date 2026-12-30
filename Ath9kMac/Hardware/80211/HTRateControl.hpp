#pragma once
#include "HT20.hpp"
#include "LegacyRateControl.hpp"
namespace Ath9k { namespace HTRateControl {
using Plan=LegacyRateControl::Plan;using Statistics=LegacyRateControl::Statistics;
struct Airtime {
    uint16_t psduBytes=0;
    unsigned overheadUs=94;
};
// One sample per member of the first physical transmission. The remaining
// attempts include hardware series and subsequent software submissions.
struct Delivery {
    struct Counts {uint64_t attempts=0,acks=0;};
    Counts first[24]={},repeat[24]={};
    void add(unsigned mcs,unsigned attempts,unsigned acked,unsigned initial,bool firstACK){
        first[mcs].attempts+=initial;
        first[mcs].acks+=firstACK?acked:0;
        repeat[mcs].attempts+=attempts-initial;
        repeat[mcs].acks+=firstACK?0:acked;
    }
};
// Use channel occupancy other than received traffic as a contention hint.
// No radio writes here. Stale or inconsistent survey samples have no vote.
struct Load {
    unsigned busy=0,valid=0;
    bool congested=false;
    uint64_t last=0;
    void observe(unsigned cycles,unsigned occupied,unsigned received,uint64_t now,unsigned transmitted=0){
        const bool invalid=!cycles||occupied>cycles||received>occupied||transmitted>cycles;
        if(invalid||now<last||now-last>1500)*this=Load();
        if(invalid)return;
        // Conservative lower bound. RX-clear may overlap local TX.
        const unsigned remaining=occupied-received;
        const auto pct=unsigned(100ULL*(remaining>transmitted?remaining-transmitted:0U)/cycles);
        busy=valid?(3U*busy+pct+2)/4:pct;
        last=now;
        if(valid<3)++valid;
        if(valid>=3&&busy>=65)congested=true;
        else if(busy<=45)congested=false;
    }
    bool high(uint64_t now)const{return congested&&now>=last&&now-last<=1500;}
    unsigned budget(unsigned round,bool priority,uint64_t now)const{
        unsigned us=round>=2?4000:round?5000:6000;
        if(high(now))us-=750;
        return priority&&us>3000?3000:us;
    }
};
struct State {
    uint32_t supported=0;uint8_t base=0,best=0,cursor=0,sinceProbe=0;bool shortGI=false,wide=false;
    // Jump, incremental and lower-rate samples advance independently. An
    // interleaved index covers every supported GI and bandwidth of each MCS.
    // Sudden loss of spatial multiplexing. Temporarily restrict both
    // sampling and retry chains, but retain the negotiated MCS bitmap.
    uint64_t streamUntil=0,streamFallbacks=0,lastProbeMs=0;
    // Failures in one TX result are correlated, even across retry series.
    uint64_t lastWeakMs[2]={};
    uint8_t weakResults[2]={};
    // First transmissions only. Each bin is consumed at 31 attempts and
    // therefore holds at most 30 between calls, even for large aggregates.
    struct Evidence {uint8_t attempts=0,acks=0;};
    Evidence ordinary[4][24]={};
    void clearEvidence(){for(auto &row:ordinary)for(auto &e:row)e={};}
    // Track aggregate length by bandwidth, guard interval and NSS. A new
    // submission counts once even when several hardware series were tried.
    struct Group {
        uint32_t averageQ8=0;
        uint64_t last=0;
        unsigned observations=0;
        void observe(unsigned n,uint64_t t){
            const auto q=n*256U;
            if(!observations||t<last||t-last>=5000){observations=1;averageQ8=q;}
            else{if(observations<255)++observations;averageQ8=(averageQ8*3+q+2)/4;}
            last=t;
        }
    };
    Group groups[4][3]={};
    uint64_t sampledAt[4][24]={};
    uint64_t aggregateEstimates=0,betterFallbacks=0;
    uint16_t estimatedBytes(unsigned v,unsigned i,uint16_t bytes,uint16_t queued)const{
        if(v>=4||i>=24)return queued?queued:bytes;
        const auto &g=groups[v][i/8];
        if(!queued||g.observations<4||queued<=bytes)return queued?queued:bytes;
        const auto estimate=(unsigned(bytes)*g.averageQ8+128)/256;
        return estimate<queued?uint16_t(estimate):queued;
    }
    // Short-lived delivery evidence for one MCS/GI/width. Do not rewrite
    // the long-term IIR or use retry series as independent loss votes.
    struct Burst {
        uint64_t at=0;
        uint8_t bad=0;
        bool limited()const{return bad>=2;}
    } burst[4][24]={};
    uint64_t burstReductions=0;
    void deliveryVote(unsigned v,unsigned i,unsigned frames,unsigned delivered,uint64_t now){
        auto &r=burst[v][i];
        if(now<r.at||now-r.at>250||delivered*4>=frames*3)r={};
        if(frames<4||delivered*4>frames)return;
        if(!r.limited()&&++r.bad==2)++burstReductions;
        r.at=now;
    }
    uint64_t lastDemotion[2]={};
    uint8_t repeatedDemotion[2]={};
    uint64_t extendedHolds=0;
    unsigned streamHold(unsigned ns,uint64_t now){
        if(ns<2||ns>3)return 250U;
        const unsigned i=ns-2;
        if(lastDemotion[i]&&now>=lastDemotion[i]&&now-lastDemotion[i]<=3000){
            if(repeatedDemotion[i]<3)++repeatedDemotion[i];
            ++extendedHolds;
        }else repeatedDemotion[i]=0;
        lastDemotion[i]=now;
        return 250U<<repeatedDemotion[i];
    }
    uint8_t streamCeiling=3;
    uint32_t usable()const{return supported&((1U<<(8*streamCeiling))-1U);}
    unsigned floorRate()const{
        const auto mask=usable();
        if(!mask||(mask&(1U<<base)))return base;
        unsigned low=unsigned(__builtin_ctz(mask));
        for(unsigned i=low+1;i<24;++i)
            if((mask&(1U<<i))&&speed(0,i)<speed(0,low))low=i;
        return low;
    }
    uint8_t jumpCursor=0,slowCursor=0;
    uint8_t variants=0,preferred=0,bestVariant=0,samplePhase=0;
    uint64_t submitted=0,probes=0,probeACKs=0,fallbackACKs=0,windowStartMs=0;
    // Preserve per-MCS counters for the negotiated mode. Alternative width
    // and guard interval combinations train on their own completions.
    uint16_t previous[4][24]={};
    // Two-pole filter, Q12 weights. Use a measured seed for both delays.
    void commit(unsigned v,unsigned i){
        auto &s=sample(v,i);
        if(!s.windowAttempts)return;
        const int value=int(1024U*s.windowSuccesses/s.windowAttempts);
        auto &delay=previous[v][i];
        const int filtered=s.windows?(1173*value+5273*int(s.history)-2350*int(delay)+2048)/4096:value;
        delay=s.windows?s.history:uint16_t(value);
        s.probability=s.history=uint16_t(filtered<0?0:filtered>1024?1024:filtered);
        ++s.windows;s.windowAttempts=s.windowSuccesses=0;
    }
    Statistics stats[24];
    Statistics alternative[3][24];
    static constexpr unsigned variant(bool sgi,bool ht40){return unsigned(sgi)|(ht40?2U:0U);}
    static constexpr unsigned enabledVariants(bool sgi,bool ht40,bool sgi20){
        return 1U|((ht40?sgi20:sgi)?2U:0U)|(ht40?(sgi?12U:4U):0U);
    }
    Statistics &sample(unsigned v,unsigned i){return v==preferred?stats[i]:alternative[v-(v>preferred)][i];}
    const Statistics &sample(unsigned v,unsigned i)const{return v==preferred?stats[i]:alternative[v-(v>preferred)][i];}
    static unsigned speed(unsigned v,unsigned i){return HT20::kbps(uint8_t(0x80U+i),v&1U,v&2U);}
    unsigned bestKbps()const{return supported?speed(bestVariant,best):0;}
    unsigned planVariant(const Plan &p,unsigned j)const{return p.htVariants?variant(p.sgi(j),p.wide(j)):preferred;}
    bool matches(uint32_t mask,bool sgi,bool ht40,bool sgi20=false)const{
        return supported==mask&&preferred==variant(sgi,ht40)&&variants==enabledVariants(sgi,ht40,sgi20);
    }
    void reset(){
        supported=0;base=best=cursor=sinceProbe=variants=preferred=bestVariant=samplePhase=0;
        jumpCursor=slowCursor=0;streamUntil=streamFallbacks=lastProbeMs=0;streamCeiling=3;
        extendedHolds=0;clearEvidence();
        for(unsigned i=0;i<2;++i){
            weakResults[i]=0;lastWeakMs[i]=lastDemotion[i]=0;repeatedDemotion[i]=0;
        }
        shortGI=wide=false;
        submitted=probes=probeACKs=fallbackACKs=windowStartMs=0;
        for(auto &row:groups)for(auto &g:row)g=Group();
        for(auto &row:burst)for(auto &d:row)d={};
        burstReductions=0;
        for(auto &row:sampledAt)for(auto &v:row)v=0;
        for(auto &variantHistory:previous)for(auto &delay:variantHistory)delay=0;
        for(auto &s:stats)s=Statistics();
        for(auto &v:alternative)for(auto &s:v)s=Statistics();
    }
    bool configure(uint32_t mask,bool sgi,bool ht40=false,bool sgi20=false){
        if(!mask||(mask&~0xffffffU))return false;
        reset();
        supported=mask;shortGI=sgi;wide=ht40;base=0;while(!(mask&(1U<<base)))++base;
        for(unsigned i=0;i<24;++i)if((mask&(1U<<i))&&HT20::kbps(uint8_t(0x80+i))<HT20::kbps(uint8_t(0x80+base)))base=uint8_t(i);
        variants=uint8_t(enabledVariants(sgi,ht40,sgi20));
        bestVariant=preferred=uint8_t(variant(sgi,ht40));
        best=base;cursor=uint8_t((base+1)*4+preferred);return true;
    }
    void update(uint64_t now){
        if(streamUntil&&now>=streamUntil){streamUntil=0;streamCeiling=3;}
        if(!windowStartMs){windowStartMs=now;return;}
        if(now<windowStartMs||now-windowStartMs<100)return;
        for(auto &row:groups)for(auto &g:row)
            if(g.observations&&(now<g.last||now-g.last>=5000))g=Group();
        windowStartMs=now;
        for(unsigned v=0;v<4;++v)if(variants&(1U<<v))for(unsigned i=0;i<24;++i){
            if(!(supported&(1U<<i)))continue;
            auto &s=sample(v,i);
            auto &d=burst[v][i];
            if(d.bad&&(now<d.at||now-d.at>250))d={};
            ordinary[v][i]={};
            commit(v,i);
            if(s.attempts&&!s.stale&&now>=s.lastFeedbackMs&&now-s.lastFeedbackMs>=5000){
                s.stale=true;
                if(s.probability>256)s.probability=256;
                s.history=previous[v][i]=s.probability;
            }
        }
    }
    uint32_t score(unsigned v,unsigned i,uint16_t length,const Airtime &airtime)const{
        const auto offered=uint16_t(airtime.psduBytes?airtime.psduBytes:length+4);
        const auto bytes=estimatedBytes(v,i,uint16_t(length+4),offered);
        const auto us=HT20::budgetDuration(uint8_t(0x80+i),bytes,v&1U,v&2U)+airtime.overheadUs;
        const auto probability=sample(v,i).probability;
        // Cap the throughput estimate at 90 percent as in Minstrel HT.
        // Scale payload and duration together, otherwise shorter batches look faster.
        const auto goodput=uint64_t(length)*8U*(probability>922?922:probability)*1000U;
        return probability<102||!us?0:uint32_t(goodput*bytes/(uint64_t(us)*offered));
    }
    // On software retries give delivery probability more weight than on
    // new traffic. Keep the normal score and the per-mode histories intact.
    uint32_t rank(unsigned v,unsigned i,uint16_t length,const Airtime &airtime,unsigned retry)const{
        const auto raw=score(v,i,length,airtime);
        const auto value=burst[v][i].limited()?raw/4U:raw;
        if(!retry)return value;
        const auto prob=sample(v,i).probability;
        const auto adjusted=uint64_t(value)*prob/1024U;
        return uint32_t(retry==1?adjusted:adjusted*prob/1024U);
    }
    // Use the most reliable recent sample within a useful throughput band.
    // At equal probabilities prefer the faster candidate.
    unsigned reliableRate(uint16_t length,const Airtime &airtime,unsigned ceiling,
                          unsigned minScore)const{
        unsigned selected=96,bestProbability=0,bestScore=0;
        for(unsigned v=0;v<4;++v)if(variants&(1U<<v))for(unsigned i=0;i<24;++i){
            if(!(usable()&(1U<<i))||speed(v,i)>=ceiling)continue;
            const auto &s=sample(v,i);
            if(burst[v][i].limited()||s.stale||s.attempts<8||s.successes<4||s.probability<384)continue;
            const auto value=score(v,i,length,airtime);
            if(value<minScore)continue;
            const auto prob=unsigned(s.probability);
            if(prob>bestProbability||(prob==bestProbability&&value>bestScore)){
                bestProbability=prob;bestScore=value;selected=i*4+v;
            }
        }
        return selected;
    }
    void choose(uint16_t length,const Airtime &airtime={},unsigned retry=0){
        best=uint8_t(floorRate());bestVariant=preferred;
        uint32_t highest=0;
        for(unsigned v=0;v<4;++v)if(variants&(1U<<v))for(unsigned i=0;i<24;++i){
            if(!(usable()&(1U<<i)))continue;
            const auto &s=sample(v,i);
            if(s.stale||s.successes<2||s.probability<256)continue;
            const auto value=rank(v,i,length,airtime,retry);
            // At nearly equal estimated goodput prefer fewer streams only
            // if the narrower stream set has measurably better delivery.
            const auto current=sample(bestVariant,best).probability;
            const bool fewer=i/8<best/8&&s.probability>=current+64U;
            const bool more=i/8>best/8&&current>=s.probability+64U;
            if(uint64_t(value)>uint64_t(highest)+(more?highest/24U:0U)||(fewer&&value>=highest-highest/24U)){
                highest=value;best=uint8_t(i);bestVariant=uint8_t(v);
            }
        }
        if(highest)return;
        const auto &floor=sample(preferred,best);
        if(!floor.stale&&floor.attempts<8)return; // untrained bootstrap
        // Under widespread loss the normal 25% cut can reject every
        // measured candidate. Rank real samples only, never the cold prior.
        for(unsigned v=0;v<4;++v)if(variants&(1U<<v))for(unsigned i=0;i<24;++i){
            if(!(usable()&(1U<<i)))continue;
            const auto &s=sample(v,i);
            if(s.stale||s.attempts<8||s.successes<2||!s.probability)continue;
            const auto value=rank(v,i,length,airtime,retry);
            const auto rescue=value?value:unsigned(s.probability);
            if(rescue>highest){highest=rescue;best=uint8_t(i);bestVariant=uint8_t(v);}
        }
    }
    // After bootstrap, rotate through incremental, jump and slow samples
    // in the Minstrel HT sequence. Keep different width/GI histories apart.
    // Walk at most the 96 local HT variants, without an unbounded search.
    unsigned nextSample(uint64_t now=0){
        const bool bootstrap=submitted<=128;
        const unsigned phase=samplePhase;
        if(!bootstrap)samplePhase=uint8_t((phase+1)%6);
        const auto &current=sample(bestVariant,best);
        const bool weak=current.attempts&&current.probability<256;
        const auto rate=bestKbps();
        unsigned step=96,jump=96,slow=96,other=96,oldest=96;
        uint64_t age=0;
        uint32_t nearest=0,jumpDistance=96,slowDistance=96;
        for(unsigned j=0;j<96;++j){
            const unsigned id=(cursor+j)%96,i=id/4,v=id%4;
            if(!(usable()&(1U<<i))||!(variants&(1U<<v))||(i==best&&v==bestVariant))continue;
            const auto &s=sample(v,i);
            const auto bitrate=speed(v,i);
            const bool cold=s.stale||s.attempts<4;
            if(bootstrap){
                if(cold||weak||bitrate>rate)return id;
                continue;
            }
            // Do not spend consecutive probes on the same failed variant.
            // Expire the exclusion so that a recovered path is rediscovered.
            const auto last=sampledAt[v][i];
            if(last&&now>=last&&now-last<(s.attempts>=8&&s.probability<102?500U:50U)){
                // Keep the probe clock alive on sparse negotiated masks.
                // If everything useful is cooling down, revisit the oldest.
                if((bitrate>rate||weak||cold)&&(oldest==96||now-last>age)){
                    oldest=id;age=now-last;
                }
                continue;
            }
            if(bitrate>rate){
                if(step==96||bitrate<nearest){step=id;nearest=bitrate;}
                const unsigned dist=(id+96U-jumpCursor)%96U;
                if(bitrate>rate+rate/4&&dist<jumpDistance){jump=id;jumpDistance=dist;}
            }else if((weak||bitrate*2>=rate)&&(cold||weak||phase==5)){
                const unsigned dist=(id+96U-slowCursor)%96U;
                if(dist<slowDistance){slow=id;slowDistance=dist;}
            }else if(cold&&other==96)other=id;
        }
        if((phase==5||weak)&&slow!=96){
            slowCursor=uint8_t((slow+1U)%96);return slow;
        }
        if((phase&1U)&&jump!=96){
            jumpCursor=uint8_t((jump+1U)%96);return jump;
        }
        if(step!=96)return step;
        if(slow!=96)slowCursor=uint8_t((slow+1U)%96);
        return slow!=96?slow:other!=96?other:oldest;
    }
    Plan select(uint16_t length,uint64_t now,const Airtime &airtime={},bool allowProbe=true,unsigned retry=0){
        Plan p;if(!supported||length<26||length>2046)return p;update(now);choose(length,airtime,retry);p.length=length;
        unsigned primary=best,mode=bestVariant;++submitted;
        if(retry){
            const auto target=score(mode,primary,length,airtime);
            const auto safe=reliableRate(length,airtime,~0U,target/(retry==1?2U:3U));
            if(safe<96&&sample(safe%4,safe/4).probability>=sample(mode,primary).probability+(retry==1?48U:24U)){
                primary=safe/4;mode=safe%4;
            }
        }
        // Retried MPDUs still use current feedback. Leave any pending probe
        // for fresh data so a probe cannot split a retry batch.
        if(!retry&&allowProbe&&sinceProbe<255)++sinceProbe;
        p.htVariants=true;
        // Once bootstrapped, pace probes by time like Minstrel HT. Keep at
        // least fifteen intervening selections after bootstrap.
        const bool sampleDue=submitted<=128||now<lastProbeMs||now-lastProbeMs>=20;
        if(!retry&&allowProbe&&sinceProbe>=(submitted<=128?4U:16U)&&sampleDue){
            sinceProbe=0;
            const unsigned candidate=nextSample(now);
            if(candidate<96){
                primary=candidate/4;mode=candidate%4;p.probe=true;sampledAt[mode][primary]=now;
                cursor=uint8_t((candidate+1)%96);lastProbeMs=now;++probes;
            }
        }
        auto add=[&](unsigned v,unsigned i){
            if(v&1U)p.sgiSeries|=uint8_t(1U<<p.used);
            if(v&2U)p.wideSeries|=uint8_t(1U<<p.used);
            p.series[p.used++]={uint8_t(0x80U+i),1};
        };
        if(airtime.psduBytes&&groups[mode][primary/8].observations>=4)++aggregateEstimates;
        add(mode,primary);
        const unsigned floor=floorRate();
        const auto &robust=sample(0,floor);
        const unsigned baseVariant=!robust.stale&&robust.successes>=2&&robust.probability>=stats[floor].probability?0:preferred;
        auto previous=speed(mode,primary);
        while(p.used<3){
            unsigned next=24,nextVariant=0;
            uint32_t highest=0;
            unsigned quality=0;
            for(unsigned v=0;v<4;++v)if(variants&(1U<<v))for(unsigned i=0;i<24;++i){
                if(i==floor||!(usable()&(1U<<i)))continue;
                const auto &s=sample(v,i);
                if(speed(v,i)>=previous||s.stale)continue;
                const bool measured=s.successes>=2&&s.probability>=256;
                if(v!=preferred&&!measured)continue;
                // Never let a default 100% prior beat an observed fallback.
                // Keep a cold preferred variant available during bootstrap.
                const bool reliable=measured&&s.probability>=768&&!burst[v][i].limited();
                const unsigned tier=measured?((p.used==2||retry)&&reliable?3U:2U):s.attempts?0U:1U;
                const auto value=rank(v,i,length,airtime,p.used==2||retry?1U:0U);
                if(value&&(tier>quality||(tier==quality&&value>highest))){
                    next=i;nextVariant=v;highest=value;quality=tier;
                }
            }
            if(p.used==2&&next!=24){
                const auto safe=reliableRate(length,airtime,previous,score(nextVariant,next,length,airtime)/2U);
                if(safe<96&&(safe/4!=floor||sample(safe%4,floor).probability>=768)){
                    next=safe/4;nextVariant=safe%4;
                }
            }
            // Use the best measured probability as the last useful retry,
            // even if all intermediate MCS choices are untrained.
            if(p.used==1&&quality<2){
                const auto safe=reliableRate(length,airtime,previous,1);
                if(safe<96&&(safe/4!=floor||sample(safe%4,floor).probability>=768)){
                    next=safe/4;nextVariant=safe%4;++betterFallbacks;
                }
            }
            if(next==24)break;
            add(nextVariant,next);previous=speed(nextVariant,next);
        }
        // The slowest MCS is not necessarily the safest. Keep it available
        // during bootstrap or when it is the only viable rescue path.
        const auto &low=sample(baseVariant,floor);
        const bool weakFloor=low.stale||(low.attempts>=16&&low.probability<512);
        const auto &tail=sample(planVariant(p,p.used-1),p.series[p.used-1].rate&31U);
        const bool usefulTail=p.used>=2&&!tail.stale&&tail.successes>=4&&tail.probability>=low.probability;
        if(p.series[p.used-1].rate!=uint8_t(0x80+floor)&&speed(baseVariant,floor)<previous&&
           !(weakFloor&&usefulTail))add(baseVariant,floor);
        // A probe below the normal rate may have no slower fallback.
        // Keep the probe at one try and restore a proven negotiated rate.
        if(p.probe&&p.used==1&&(best!=primary||bestVariant!=mode)){
            const auto &known=sample(bestVariant,best);
            if(!known.stale&&known.attempts>=8&&known.successes>=4&&known.probability>=384){
                add(bestVariant,best);
                ++betterFallbacks;
            }
        }
        boundRetries(p,uint16_t(length+4),15,1023);
        return p;
    }
    void boundRetries(Plan &p,uint16_t wireBytes,unsigned cwMin,unsigned cwMax,unsigned overheadUs=50,unsigned budgetUs=0)const{
        // Reserve one attempt at each fallback. Extra attempts compete for
        // a 6 ms airtime budget with growing EDCA backoff, similar to
        // mac80211 Minstrel's retry segment. The radio still owns retries.
        constexpr unsigned maxAttempts=13;
        const unsigned segmentUs=budgetUs&&budgetUs<6000?budgetUs:6000;
        if(!p.used||p.used>4)return;
        uint32_t duration[4]={};
        unsigned limit[4]={};
        for(unsigned j=0;j<p.used;++j){
            const auto v=planVariant(p,j);
            const auto &s=sample(v,p.series[j].rate&31U);
            duration[j]=HT20::budgetDuration(p.series[j].rate,wireBytes,v&1U,v&2U,p.stbc)+overheadUs;
            limit[j]=(j==0&&p.probe)||burst[v][p.series[j].rate&31U].limited()||s.stale||(s.attempts&&s.probability<205)?1:s.probability>=768?4:2;
            if(j&&((p.series[j].rate&31U)==floorRate())&&s.attempts>=16&&s.probability<512)
                limit[j]=1;
            p.series[j].tries=1;
        }
        cwMin=cwMin<1024?cwMin:1023;
        cwMax=cwMax<1024?cwMax:1023;
        if(cwMax<cwMin)cwMax=cwMin;
        unsigned contention=cwMin,spent=0;
        auto nextBackoff=[&](){
            const unsigned delay=(9U*contention)/2U;
            contention=(contention*2U+1U)<cwMax?contention*2U+1U:cwMax;
            return delay;
        };
        for(unsigned j=0;j<p.used;++j){
            const auto cost=duration[j]+nextBackoff();
            // The first transmission is mandatory. A shared-HAL caller
            // can explicitly limit the following series as well as retries.
            if(j&&budgetUs&&spent+cost>segmentUs){
                for(unsigned k=j;k<p.used;++k)p.series[k]={};
                p.used=uint8_t(j);
                p.wideSeries&=uint8_t((1U<<j)-1);
                p.sgiSeries&=uint8_t((1U<<j)-1);
                break;
            }
            spent+=cost;
        }
        unsigned attempts=p.used;
        for(unsigned j=0;j<p.used&&attempts<maxAttempts;++j){
            while(p.series[j].tries<limit[j]&&attempts<maxAttempts){
                const unsigned additional=duration[j]+(9U*contention)/2U;
                if(spent+additional>segmentUs)break;
                spent+=additional;(void)nextBackoff();
                ++p.series[j].tries;++attempts;
            }
        }
    }
    bool feedback(const Plan &p,uint8_t final,bool ack,uint8_t retries,uint64_t now){
        return feedbackBatch(p,final,ack?1U:0U,1,retries,now);
    }
    bool feedbackBatch(const Plan &p,uint8_t final,unsigned acked,unsigned frames,uint8_t retries,uint64_t now,bool softwareRetry=false,Delivery *delivery=nullptr){
        if(!p.used||p.used>4||final>=p.used||!frames||frames>64||acked>frames)return false;
        for(unsigned j=0;j<=final;++j)if(!HT20::rate(p.series[j].rate)||!(supported&(1U<<(p.series[j].rate&31U)))||
           !(variants&(1U<<planVariant(p,j)))||!p.series[j].tries)return false;
        update(now);
        if(!softwareRetry&&!p.probe&&frames>1)
            groups[planVariant(p,0)][(p.series[0].rate&31U)/8].observe(frames,now);
        if(!softwareRetry&&!p.probe)
            deliveryVote(planVariant(p,0),p.series[0].rate&31U,frames,final?0:acked,now);
        unsigned weak=0;
        for(unsigned j=0;j<=final;++j){auto &s=sample(planVariant(p,j),p.series[j].rate&31U);
            unsigned attempts=j<final?p.series[j].tries:unsigned(retries)+1U;if(attempts>p.series[j].tries)attempts=p.series[j].tries;
            attempts*=frames;
            if(delivery)delivery->add(p.series[j].rate&31U,attempts,j==final?acked:0,
                (!softwareRetry&&!j)?frames:0,!softwareRetry&&!j&&!final&&attempts==frames);
            s.attempts+=attempts;s.windowAttempts+=attempts;s.lastFeedbackMs=now;s.stale=false;
            if(acked&&j==final){s.successes+=acked;s.windowSuccesses+=acked;s.bytes+=uint64_t(p.length)*acked;}
            const auto sample=1024U*s.windowSuccesses/s.windowAttempts;
            s.probability=uint16_t(s.windows?(s.history+sample)/2U:sample);
            // The probability estimator also sees probes and software
            // retries. Do not let those samples cast or cancel an NSS vote.
            const unsigned mcs=p.series[j].rate&31U,streams=1U+mcs/8;
            if(!p.probe&&!softwareRetry&&j<2&&streams>1&&streams<=streamCeiling&&
               (supported&((1U<<(8*(streams-1)))-1U))){
                auto &e=ordinary[planVariant(p,j)][mcs];
                const unsigned n=e.attempts+attempts,ok=e.acks+(j==final?acked:0U);
                if(n>30){
                    if(4U*ok<n)weak|=1U<<streams;
                    e={};
                }else e={uint8_t(n),uint8_t(ok)};
            }
            if(s.windowAttempts>=32)commit(planVariant(p,j),p.series[j].rate&31U);
        }
        // Decide only after the last series. A working rate at the same NSS
        // must survive a failed faster rate. Count at most one vote per PPDU.
        if(!p.probe&&!softwareRetry){
            const unsigned delivered=1U+(p.series[final].rate&31U)/8;
            for(unsigned ns=2;ns<=3;++ns){
                const unsigned i=ns-2;
                if(now<lastWeakMs[i]||now-lastWeakMs[i]>250||
                   (acked*4>=frames&&delivered>=ns))weakResults[i]=0;
                if((weak&(1U<<ns))&&!(acked*4>=frames&&delivered>=ns)){
                    lastWeakMs[i]=now;
                    if(weakResults[i]<2)++weakResults[i];
                }
            }
            for(unsigned ns=2;ns<=3;++ns){
                if(ns<=streamCeiling&&weakResults[ns-2]>=2){
                    streamCeiling=uint8_t(ns-1);streamUntil=now+streamHold(ns,now);++streamFallbacks;
                    weakResults[0]=weakResults[1]=0;clearEvidence();
                    break;
                }
            }
        }
        if(p.probe&&acked&&!final)++probeACKs;
        if(acked&&final)++fallbackACKs;
        choose(p.length);return true;
    }
};
} }
