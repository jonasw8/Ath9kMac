#pragma once
#include <stddef.h>
#include <stdint.h>
namespace Ath9k { namespace PowerSave {
enum class Phase:uint8_t {Awake,Entering,Dozing,Exiting,Failed};
enum class Null:uint8_t {None,Enter,Exit,ScanEnter,ScanExit,Trigger};
struct Beacon {
    bool valid=false,unicast=false,multicast=false;
    uint8_t dtimCount=0,dtimPeriod=0;
    uint16_t intervalTU=0,aid=0,frequencyMHz=0;
    uint32_t generation=0;uint64_t tsf=0,seenMs=0;
};
inline uint16_t le16(const uint8_t *p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline bool observe(const uint8_t *p,size_t n,uint16_t aid,uint16_t frequency,uint32_t generation,uint64_t now,Beacon &out){
    Beacon candidate;
    if(!p||n<36||(p[0]&0xfcU)!=0x80U||(p[1]&0x43U)||!aid||aid>2007||!generation)return false;
    candidate.intervalTU=le16(p+32);if(candidate.intervalTU<10)return false;
    bool tim=false;
    for(size_t at=36;at<n;){if(n-at<2)return false;const auto id=p[at++],len=p[at++];if(len>n-at)return false;
        if(id==5){if(tim||len<4||!p[at+1]||p[at]>=p[at+1])return false;
            tim=true;candidate.dtimCount=p[at];candidate.dtimPeriod=p[at+1];
            candidate.multicast=!p[at]&&(p[at+2]&1U);
            const unsigned first=p[at+2]&0xfeU,octet=aid/8;
            candidate.unicast=octet>=first&&octet-first<unsigned(len-3)&&(p[at+3+octet-first]&(1U<<(aid&7U)));}
        at+=len;
    }
    if(!tim)return false;
    for(unsigned i=0;i<8;++i)candidate.tsf|=uint64_t(p[24+i])<<(8*i);
    candidate.aid=aid;candidate.frequencyMHz=frequency;candidate.generation=generation;candidate.seenMs=now;
    candidate.valid=true;out=candidate;return true;
}
struct Schedule {uint32_t nextTBTT=0,nextTIM=0,nextDTIM=0,interval=0,dtimPeriod=0;};
inline bool schedule(const Beacon &b,uint64_t tsf,uint64_t now,uint16_t frequency,uint32_t generation,Schedule &out){
    out=Schedule();
    if(!b.valid||b.generation!=generation||b.frequencyMHz!=frequency||!b.dtimPeriod||
       now<b.seenMs||now-b.seenMs>uint64_t(b.intervalTU)*2048U/1000U||tsf<b.tsf)return false;
    const uint64_t interval=uint64_t(b.intervalTU)*1024U,period=interval*b.dtimPeriod;
    if(interval<10240||period>UINT32_MAX||tsf>UINT64_MAX-interval)return false;
    const uint64_t next=(tsf/interval+1)*interval;
    const uint64_t beacon=(b.tsf/interval)*interval;
    const uint64_t offset=interval*(b.dtimCount?b.dtimCount:b.dtimPeriod);
    if(beacon>UINT64_MAX-offset)return false;
    uint64_t dtim=beacon+offset;
    if(dtim<next){const uint64_t distance=next-dtim;
        const uint64_t steps=distance/period+(distance%period!=0);
        if(steps>(UINT64_MAX-dtim)/period)return false;
        dtim+=steps*period;}
    if(next<3072||dtim<3072)return false;
    out.nextTBTT=uint32_t(next);out.nextTIM=uint32_t(next-3072);out.nextDTIM=uint32_t(dtim-3072);
    out.interval=uint32_t(interval);out.dtimPeriod=uint32_t(period);return true;
}
// Stay awake for TIM/DTIM, the next service period and its response.
inline unsigned idleWindow(uint64_t now,uint64_t remaining,uint64_t triggerDue,
                           bool scheduled,unsigned losses){
    if(remaining<=12||losses)return 0;
    const unsigned budget=remaining>40?30U:unsigned(remaining-10);
    if(!scheduled)return budget;
    if(triggerDue<=now||triggerDue-now<=2)return 0;
    const auto available=triggerDue-now-2;
    return available<budget?unsigned(available):budget;
}
struct ServicePolicy {
    unsigned empty=0,failures=0;
    bool suspended=false;
    void lost(){
        empty=0;
        if(failures<3)++failures;
        suspended=failures>=3;
    }
    uint64_t retryAt=0;
    unsigned restarts=0;
    void failedAt(uint64_t t){
        lost();
        if(suspended&&!restarts&&!retryAt)retryAt=t+60000;
    }
    bool resume(uint64_t t,bool safe){
        if(!safe||!suspended||!retryAt||t<retryAt||restarts)return false;
        retryAt=0;failures=empty=0;suspended=false;++restarts;
        return true;
    }
    unsigned delivered(bool onlyNull,bool more){
        failures=0;
        if(more||!onlyNull)empty=0;
        else if(empty<5)++empty;
        // Back off only after two consecutive empty periods.
        return more?1U:empty<3?100U:empty<5?200U:400U;
    }
};
struct State {
    bool enabled=false,exitNeeded=false;Phase phase=Phase::Awake;Beacon beacon;
    uint64_t lastActivity=0,deadline=0,entries=0,exits=0,failures=0,dozes=0,wakes=0;
    bool servicePeriod=false;
    uint64_t nextTrigger=0,eospDeadline=0,triggers=0,eosp=0,triggerTimeouts=0;
    void trigger(uint64_t now){
        servicePeriod=true;eospDeadline=now+40;nextTrigger=now+100;++triggers;
    }
    void endPeriod(){
        if(servicePeriod){servicePeriod=false;++eosp;}
    }
    unsigned attempts=0;
    void reset(bool enable=false){servicePeriod=false;nextTrigger=eospDeadline=0;enabled=enable;phase=Phase::Awake;beacon=Beacon();exitNeeded=false;attempts=0;deadline=0;lastActivity=0;}
    void activity(uint64_t now){lastActivity=now;}
    bool blocksData()const{return enabled&&phase!=Phase::Awake;}
    Null wanted(uint64_t now,bool busy,bool eligible)const{
        if(!enabled||phase==Phase::Failed)return Null::None;
        if(phase==Phase::Dozing&&(busy||exitNeeded||beacon.unicast||beacon.multicast))return Null::Exit;
        if(phase==Phase::Awake&&eligible&&!busy&&now>=lastActivity&&now-lastActivity>=200&&
           !beacon.unicast&&!beacon.multicast)return Null::Enter;
        return Null::None;
    }
    void queued(Null kind,uint64_t now){phase=kind==Null::Enter?Phase::Entering:Phase::Exiting;deadline=now+2000;++attempts;}
    void completed(Null kind,bool ack,uint64_t now){
        if(!enabled)return;
        if(kind==Null::Trigger){
            if(!ack){servicePeriod=false;exitNeeded=true;++failures;}
            return;
        }
        servicePeriod=false;
        if(ack){attempts=0;exitNeeded=false;if(kind==Null::Enter){phase=Phase::Dozing;++entries;}
            else{phase=Phase::Awake;activity(now);++exits;}return;}
        ++failures;exitNeeded=true;phase=attempts>=3?Phase::Failed:Phase::Dozing;
    }
};
} }
