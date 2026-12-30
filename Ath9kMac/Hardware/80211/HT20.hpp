#pragma once
#include <stdint.h>
#include <stddef.h>
#include "LegacyTXPolicy.hpp"
#include "WMM.hpp"
#include "../../../Shared/Ath9kHTCapabilities.h"
// Shared HT20/HT40 station policy for up to three spatial streams.
namespace Ath9k { namespace HT20 {
inline uint16_t le16(const uint8_t *p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline void put16(uint8_t *p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
constexpr unsigned kWindow=64,kMaximumAggregate=65535;
constexpr uint16_t kBits[8]={26,52,78,104,156,208,234,260};
constexpr uint16_t kBits40[8]={54,108,162,216,324,432,486,540};
inline bool rate(uint8_t code){return code>=0x80&&code<0x98;}
inline uint32_t kbps(uint8_t code,bool shortGI=false,bool wide=false){
    if(!rate(code))return 0;
    const unsigned m=code&31U;
    return uint32_t(wide?kBits40[m%8]:kBits[m%8])*(m/8+1)*10000U/(shortGI?36U:40U);
}
// The station can use legacy modulation on an HT connection as well.
inline uint32_t frameRateKbps(uint8_t code,bool shortGI=false,bool wide=false){
    return rate(code)?kbps(code,shortGI,wide):LegacyTXPolicy::kbps(code);
}
inline uint16_t duration(uint8_t code,uint16_t bytesWithFCS,bool shortGI=false,bool wide=false,bool stbc=false){
    if(!rate(code))return 0;
    const unsigned m=code&31U,streams=m/8+1;
    const unsigned bits=(wide?kBits40[m%8]:kBits[m%8])*streams;
    unsigned symbols=(uint32_t(bytesWithFCS)*8U+22U+bits-1)/bits;
    const bool encoded=stbc&&streams==1;
    if(encoded)symbols=(symbols+1U)&~1U;
    const unsigned us=32U+4U*(encoded?2:streams)+(shortGI?(symbols*18U+4U)/5U:4U*symbols);
    return uint16_t(us>65535U?65535U:us);
}
// The hardware duration field follows ath_pkt_duration. Keep one extra
// training interval in the scheduler's conservative three-stream budget.
inline unsigned budgetDuration(uint8_t code,uint16_t bytes,bool sgi,bool wide,bool stbc=false){
    return unsigned(duration(code,bytes,sgi,wide,stbc))+(rate(code)&&code>=0x90?4U:0U);
}
// Air-time estimate for the first try of each rate in an aggregate.
// A subframe is admitted only if at least the two leading rates fit.
struct RetrySegment {
    unsigned cw,maximum,spent=0;
    RetrySegment(unsigned low,unsigned high):cw(low>1023?1023:low),maximum(high>1023?1023:high){
        if(maximum<cw)maximum=cw;
    }
    bool add(unsigned usec){
        spent+=usec+9U*cw/2;
        cw=2U*cw+1U<maximum?2U*cw+1U:maximum;
        return spent<=6000;
    }
};
inline uint16_t ackDuration(const uint8_t *rates,unsigned count,uint8_t code){
    const auto speed=kbps(code);return LegacyTXPolicy::ackDuration(rates,count,speed<12000?0x0b:speed<24000?0x0a:0x09,false);
}
struct Peer {
    bool rxLDPC=false,rxSTBC=false;
    bool ht=false,wmm=false,uapsd=false,operation=false,shortGI=false,shortGI40=false,wide=false,intolerant=false,valid=false;
    int8_t secondary=0;bool operationWide=false;
    uint32_t rxMCS=0,advertisedMCS=0;uint16_t maximumAMSDU=3839;uint16_t maximumAggregate=8191;
    uint8_t smps=3; // HT capability encoding: static=0, dynamic=1, disabled=3.
    uint8_t density=0,protection=0,paramSet=0;
    uint16_t cwMin=15,cwMax=1023;uint8_t aifs=3;
    WMM::Parameters ac[4];
    bool capabilities(const uint8_t *p,size_t n){
        if(!p||n!=26||ht)return false;
        rxLDPC=(le16(p)&1U)!=0;rxSTBC=(le16(p)&0x300U)!=0;
        ht=true;shortGI=(le16(p)&0x20U)!=0;shortGI40=(le16(p)&0x40U)!=0;wide=(le16(p)&2U)!=0;intolerant=(le16(p)&0x4000U)!=0;
        advertisedMCS=le16(p+3)|(uint32_t(p[5])<<16);smps=uint8_t((le16(p)>>2)&3U);if(smps==2)return false;
        rxMCS=smps==0?uint16_t(advertisedMCS&255U):advertisedMCS;
        maximumAMSDU=(le16(p)&0x800U)?7935:3839;density=(p[2]>>2)&7U;
        const uint32_t maximum=(1U<<(13U+(p[2]&3U)))-1U;
        maximumAggregate=uint16_t(maximum<kMaximumAggregate?maximum:kMaximumAggregate);return rxMCS!=0;
    }
    bool htOperation(const uint8_t *p,size_t n,uint8_t channel){
        if(!p||n!=22||operation||p[0]!=channel)return false;
        operation=true;protection=uint8_t(le16(p+2)&3U);
        if((p[1]&3U)==2U)return false;
        secondary=(p[1]&3U)==1U?1:(p[1]&3U)==3U?-1:0;operationWide=(p[1]&4U)&&secondary;return true;
    }
    bool parameters(const uint8_t *p,size_t n){
        if(!p)return false;
        if(n<6||p[0]!=0||p[1]!=0x50||p[2]!=0xf2||p[3]!=2)return true;
        if(p[4]!=1)return true; // WMM Information does not define EDCA.
        if(n!=24||p[5]!=1||wmm)return false;
        unsigned seen=0;
        for(unsigned i=0;i<4;++i){const auto *ac=p+8+4*i;const unsigned index=(ac[0]>>5)&3U;
            if((seen&(1U<<index))||!(ac[0]&15U)||(ac[1]&15U)>(ac[1]>>4)||(ac[1]>>4)>10)return false;
            seen|=1U<<index;
            if(!index){aifs=ac[0]&15U;cwMin=uint16_t((1U<<(ac[1]&15U))-1U);cwMax=uint16_t((1U<<(ac[1]>>4))-1U);}
            auto &parameters=this->ac[index];parameters.admission=(ac[0]&16U)!=0;
            parameters.aifs=ac[0]&15U;parameters.cwMin=uint16_t((1U<<(ac[1]&15U))-1U);
            parameters.cwMax=uint16_t((1U<<(ac[1]>>4))-1U);parameters.txop=le16(ac+2);
        }
        uapsd=(p[6]&0x80U)!=0;wmm=true;paramSet=p[6]&15U;return true;
    }
    bool ready()const{return ht&&wmm&&operation&&rxMCS;}
};
inline size_t wmmElement(uint8_t *p,size_t capacity){
    if(!p||capacity<9)return 0;
    const uint8_t wmm[]={221,7,0,0x50,0xf2,2,0,1,0};
    for(unsigned i=0;i<9;++i)p[i]=wmm[i];
    return 9;
}
inline size_t stationElements(uint8_t *p,size_t capacity,bool wide=false,unsigned streams=2,bool shortGI=true,
                              uint8_t ampdu=ATH9K_HT_AMPDU_PARAMETERS){
    if(!streams||streams>3)return 0;
    return Ath9kHTElements(p,capacity,wide,{uint8_t(streams),uint8_t(shortGI),ampdu,uint8_t(streams),uint8_t(shortGI),0,0});
}
// The hardware-key guard is additive to the legacy length floor, not
// to the peer's density floor. Only non-final members contribute padding.
inline uint8_t delimiters(uint16_t frameWithFCS,uint8_t code,bool shortGI,uint8_t density,bool wide=false,
                          bool legacyHardwareKey=false,bool firstOTP=false){
    // Match ath9k_parse_mpdudensity and ath_compute_num_delims. Round
    // spacing to whole OFDM symbols, then whole four-byte delimiters.
    constexpr unsigned densityUs[8]={0,1,1,1,2,4,8,16};
    const unsigned us=densityUs[density&7U];
    unsigned spacing=0;
    if(us&&rate(code)){
        const unsigned m=code&31U;
        const unsigned bits=(wide?kBits40[m%8]:kBits[m%8])*(m/8+1);
        const unsigned symbols=shortGI?(5U*us-4U)/18U:us/4U;
        const unsigned bytes=(symbols?symbols:1U)*bits/8U;
        if(bytes>frameWithFCS)spacing=(bytes-frameWithFCS)/4U;
    }
    unsigned extra=frameWithFCS<256?(256U-frameWithFCS+3U)/4U:0;
    if(legacyHardwareKey)extra+=10;
    if(firstOTP&&extra<60)extra=60;
    if(extra<spacing)extra=spacing;
    return uint8_t(extra>255?255:extra);
}
} }
