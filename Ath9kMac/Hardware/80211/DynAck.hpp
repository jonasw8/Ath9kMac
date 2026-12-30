#pragma once
#include <stdint.h>

// One associated HT peer. Only pair a clean unicast completion with an
// addressed ACK. Keep both directions because RX may be harvested first.
namespace Ath9k { namespace DynAck {
struct State {
    struct Event {uint32_t tsf=0;uint64_t ms=0;bool valid=false;};
    Event tx[16]={},ack[16]={};
    unsigned txIndex=0,ackIndex=0,minimum=0,maximum=0,current=0,mean=0,count=0;
    uint64_t samples=0,changes=0,lastUpdate=0,lastPair=0;
    unsigned jitter=0;
    bool active=false;
    void reset(){
        for(auto &v:tx)v.valid=false;
        for(auto &v:ack)v.valid=false;
        active=false;current=mean=jitter=count=txIndex=ackIndex=0;lastPair=lastUpdate=0;
    }
    bool start(unsigned floor,unsigned cap,uint64_t now){
        reset();
        if(!floor||floor>=cap||cap>600)return false;
        minimum=floor;maximum=current=cap;lastUpdate=lastPair=now;
        active=true;return true;
    }
    void feed(bool sent,uint32_t tsf,uint64_t now){
        if(!active)return;
        auto *opposite=sent?ack:tx;
        unsigned best=maximum+1,index=16;
        for(unsigned i=0;i<16;++i){
            auto &e=opposite[i];
            if(!e.valid)continue;
            if(now<e.ms||now-e.ms>50){e.valid=false;continue;}
            // Unsigned subtraction handles a wrap of the hardware TSF.
            const uint32_t us=sent?e.tsf-tsf:tsf-e.tsf;
            if(us>=8&&us<best){best=us;index=i;}
        }
        if(index==16){
            auto &item=sent?tx[txIndex++%16]:ack[ackIndex++%16];
            item={tsf,now,true};return;
        }
        opposite[index].valid=false;
        // An old path must not bias a new burst, even if no timer ran.
        if(now<lastPair||now-lastPair>=5000)mean=jitter=count=0;
        const auto deviation=mean?(best>mean?best-mean:mean-best):0U;
        jitter=(3U*jitter+deviation+2U)/4U;
        mean=mean?(3*mean+best+2)/4:best;
        ++samples;if(count<8)++count;
        lastPair=now;
    }
    bool silent(uint64_t now)const{
        return active&&now>=lastPair&&now-lastPair>=5000;
    }
    unsigned wanted(uint64_t now)const{
        if(!active||now<lastUpdate||now-lastUpdate<1000)return 0;
        unsigned target=maximum;
        if(now>=lastPair&&now-lastPair<5000){
            if(count<8)return 0;
            // Add a bounded guard for delay variation. The board's timeout
            // and field width remain hard lower and upper limits.
            target=mean+8+(jitter>32?64:2*jitter);
            if(target<minimum)target=minimum;
            if(target>maximum)target=maximum;
        }
        return target+3<current||target>current+3?target:0;
    }
    void applied(unsigned value,uint64_t now){
        current=value;++changes;count=0;lastUpdate=now;
        if(now>=lastPair&&now-lastPair>=5000)mean=jitter=0;
    }
};
}}
