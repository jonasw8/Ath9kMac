#pragma once
#include <stddef.h>
#include <stdint.h>
// Full-rate 2.4 GHz legacy PHY only. Durations include FCS and SIFS,
// following ath9k_hw_computetxtime(); no HT capability is implied.
namespace Ath9k { namespace LegacyTXPolicy {
constexpr unsigned count=12;
constexpr uint8_t values[count]={2,4,11,12,18,22,24,36,48,72,96,108};
constexpr uint8_t codes[count]={0x1b,0x1a,0x19,0x0b,0x0f,0x18,0x0a,0x0e,0x09,0x0d,0x08,0x0c};
inline uint8_t baseCode(uint8_t code){return code==0x1e||code==0x1d||code==0x1c?uint8_t(code&~4U):code;}
inline int index(uint8_t code){code=baseCode(code);for(unsigned i=0;i<count;++i)if(codes[i]==code)return int(i);return -1;}
inline uint32_t kbps(uint8_t code){const int i=index(code);return i<0?0:uint32_t(values[i])*500U;}
inline bool cck(uint8_t code){return baseCode(code)>=0x18&&index(code)>=0;}
inline uint8_t hardwareRate(uint8_t code,bool shortPreamble){
    code=baseCode(code);return shortPreamble&&cck(code)&&code!=0x1b?uint8_t(code|4U):code;
}
inline uint16_t duration(uint8_t code,uint16_t bytesWithFCS,bool shortPreamble=false){
    const uint32_t rate=kbps(code);if(!rate)return 0;
    const uint32_t bits=uint32_t(bytesWithFCS)*8U;
    if(cck(code))return uint16_t(10U+(shortPreamble&&baseCode(code)!=0x1b?96U:192U)+bits*1000U/rate);
    const uint32_t perSymbol=rate*4U/1000U;
    return uint16_t(16U+20U+4U*((22U+bits+perSymbol-1U)/perSymbol));
}
inline uint8_t responseRate(const uint8_t *rates,unsigned n,uint8_t primary){
    if(index(primary)<0)return 0;
    uint8_t selected=0;uint32_t best=0;
    // A response uses a basic rate of the same modulation no faster than
    // the initiating frame (IEEE 802.11 control response rate selection).
    for(unsigned i=0;rates&&i<n;++i)if(rates[i]&128U)for(unsigned j=0;j<count;++j){
        if((rates[i]&127U)==values[j]&&cck(codes[j])==cck(primary)&&
            kbps(codes[j])<=kbps(primary)&&kbps(codes[j])>best){selected=codes[j];best=kbps(selected);}
    }
    if(selected)return selected;
    // Mandatory PHY rates when no basic rate of that modulation applies.
    const uint8_t mandatory[]={0x1b,0x1a,0x19,0x18,0x0b,0x0a,0x09};
    for(auto code:mandatory)if(cck(code)==cck(primary)&&kbps(code)<=kbps(primary)&&kbps(code)>best){selected=code;best=kbps(code);}
    return selected;
}
inline uint16_t ackDuration(const uint8_t *rates,unsigned n,uint8_t primary,bool shortPreamble){
    return duration(responseRate(rates,n,primary),14,shortPreamble);
}
} }
