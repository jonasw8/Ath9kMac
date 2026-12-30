#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../../../Shared/Ath9kChannels.h"
namespace Ath9k { namespace ActiveScan {
// A bounded single-channel scan. Regulatory authorization, current IQ and
// DMA/IRQ ownership are supplied by the PCI owner, never inferred from RSSI.
struct State {
    bool requested=false;uint8_t ssid[32]={},length=0,attempts=0;
    uint16_t sequence=0;uint64_t next=0,sent=0,deferred=0;
    bool submitted=false;
    void channel(){attempts=0;next=0;submitted=false;}
    size_t probe(uint8_t *out,size_t capacity,const uint8_t mac[6],uint8_t channel,uint64_t now,bool ready){
        if(!requested||attempts>=3||now<next)return 0;
        if(!ready){++deferred;return 0;}
        if(!out||!mac||length>32||!Ath9kChannelBit(channel)||(mac[0]&1U))return 0;
        const bool band5=channel>Ath9kChannels2GHz;
        if(capacity<(band5?36U:45U)+length)return 0;
        uint8_t any=0;for(unsigned i=0;i<6;++i)any|=mac[i];if(!any)return 0;
        for(unsigned i=0;i<24;++i)out[i]=0;
        out[0]=0x40;for(unsigned i=0;i<6;++i){out[4+i]=out[16+i]=0xff;out[10+i]=mac[i];}
        const uint16_t seq=uint16_t((sequence++&4095U)<<4);out[22]=uint8_t(seq);out[23]=uint8_t(seq>>8);
        size_t at=24;out[at++]=0;out[at++]=length;
        for(unsigned i=0;i<length;++i)out[at++]=ssid[i];
        if(band5){
            const uint8_t rates[]={1,8,12,18,24,36,48,72,96,108};
            for(auto b:rates)out[at++]=b;
        }else{
            const uint8_t rates[]={1,8,0x82,0x84,0x8b,0x96,12,18,24,36,50,4,48,72,96,108,3,1,channel};
            for(auto b:rates)out[at++]=b;
        }
        ++attempts;++sent;next=now+100;return at;
    }
};
} }
