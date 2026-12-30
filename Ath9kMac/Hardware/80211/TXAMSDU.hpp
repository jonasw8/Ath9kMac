#pragma once
#include "Station.hpp"
namespace Ath9k { namespace TXAMSDU {
constexpr unsigned kMaximumFrames=8;
// Hardware TX backing is 2048 bytes including the two-byte QoS DMA pad;
// leave another 16 bytes for the CCMP header and MIC.
constexpr size_t kMaximumPlaintext=2030;
inline size_t build(const uint8_t *const frames[],const uint16_t lengths[],unsigned count,uint8_t *out,size_t capacity){
    if(!frames||!lengths||!out||count<2||count>kMaximumFrames)return 0;
    size_t total=26;
    for(unsigned i=0;i<count;++i){const auto *p=frames[i];const auto n=lengths[i];
        if(!p||n<34||n>1534||(p[0]&0xffU)!=0x88U||(p[1]&0xc7U)!=1U||
           (Station::le16(p+22)&15U)||(p[24]&0xf0U)||p[25]||
           !Station::equal(p+4,frames[0]+4,18)||p[24]!=frames[0][24])return 0;
        const uint8_t snap[]={0xaa,0xaa,3,0,0,0};if(!Station::equal(p+26,snap,6)||p[32]<6)return 0;
        const size_t subframe=14U+n-26U;
        // A-MSDU padding starts after the MAC header, not at frame offset 0.
        if(i)total=26U+((total-26U+3U)&~size_t(3U));
        if(total>capacity||subframe>capacity-total)return 0;
        total+=subframe;
    }
    if(total>kMaximumPlaintext)return 0;
    Station::copy(out,frames[0],26);out[24]|=0x80U;size_t at=26;
    for(unsigned i=0;i<count;++i){
        if(i){const auto padded=26U+((at-26U+3U)&~size_t(3U));while(at<padded)out[at++]=0;}
        const auto *p=frames[i];const auto payload=size_t(lengths[i])-26U;
        Station::copy(out+at,p+16,6);Station::copy(out+at+6,p+10,6);
        out[at+12]=uint8_t(payload>>8);out[at+13]=uint8_t(payload);
        Station::copy(out+at+14,p+26,payload);at+=14+payload;
    }
    return at;
}
} }
