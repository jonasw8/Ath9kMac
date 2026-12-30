#pragma once
#include <stddef.h>
#include <stdint.h>
namespace Ath9k { namespace WMM {
// AC indices deliberately match the four owned QCU/DCUs: BE, BK, VI, VO.
enum AC:uint8_t {BE=0,BK=1,VI=2,VO=3};
struct Parameters {uint16_t cwMin=15,cwMax=1023,txop=0;uint8_t aifs=3;bool admission=false;};
inline uint8_t category(uint8_t tid){constexpr uint8_t map[8]={BE,BK,BK,BE,VI,VI,VO,VO};return map[tid&7U];}
inline uint8_t classify(const uint8_t *p,size_t n){
    if(!p||n<14)return 0;
    const unsigned type=unsigned(p[12])<<8|p[13];
    if(type==0x8100&&n>=18)return p[14]>>5; // 802.1Q PCP
    unsigned dscp=0;
    if(type==0x0800&&n>=34&&(p[14]>>4)==4&&(p[14]&15U)>=5)dscp=p[15]>>2;
    else if(type==0x86dd&&n>=54&&(p[14]>>4)==6)dscp=((p[14]&15U)<<2)|(p[15]>>6);
    if(dscp==46||dscp==44)return 6; // EF/voice-admit
    if(dscp==1)return 1; // Lower Effort
    return uint8_t(dscp>>3);
}
inline uint8_t permittedTID(uint8_t tid,const Parameters ac[4]){
    // No admitted TSPEC. Walk only toward lower priorities (mac80211 wme.c).
    tid&=7U;
    for(;;){
        const auto current=category(tid);
        if(!ac[current].admission)return tid;
        if(current==BK)return 16;
        tid=current==VO?5:current==VI?3:2;
    }
}
struct Scheduler {
    uint8_t cursor=0;
    uint64_t airtimeUs[4]={},finish[4]={};
    // Estimated time on air, once per physical transmission, including retries.
    // The low bits in each half word are the hardware series duration in us.
    void charge(unsigned ac,const uint32_t *control,unsigned final,unsigned retries){
        if(!control||ac>=4||final>=4)return;
        uint64_t elapsed=0;
        for(unsigned i=0;i<=final;++i){
            const auto duration=(control[4+i/2]>>(16U*(i%2)))&0x7fffU;
            const auto attempts=i<final?((control[2]>>(16U+i*4))&15U):1U+retries;
            elapsed+=uint64_t(duration+50U)*attempts;
        }
        constexpr uint8_t weight[4]={4,8,2,1};
        airtimeUs[ac]+=elapsed;
        finish[ac]+=elapsed*weight[ac];
        for(auto &v:finish)if(v+32000U<finish[ac])v=finish[ac]-32000U;
    }
    // The original weighted round-robin remains the tie breaker.
    uint8_t choose(uint8_t available){
        constexpr uint8_t slots[9]={VO,VO,VI,VI,BE,BE,BE,BE,BK};
        uint64_t low=UINT64_MAX;
        for(unsigned i=0;i<4;++i)if((available&(1U<<i))&&finish[i]<low)low=finish[i];
        for(unsigned i=0;i<9;++i){const uint8_t candidate=slots[cursor];cursor=uint8_t((cursor+1)%9);
            if((available&(1U<<candidate))&&finish[candidate]==low)return candidate;}
        return 4;
    }
};
} }
