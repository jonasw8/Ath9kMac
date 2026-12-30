#pragma once
#include "../80211/Crypto.hpp"
#include "../80211/Station.hpp"
#include "../RX/AR9002RXEngine.hpp"
namespace Ath9k { namespace AR9287KeyCache {
constexpr uint8_t kPairwise=4;
constexpr uint32_t base(unsigned index){return 0x8800U+32U*index;}
struct State {
    bool programmed=false,erasureRequired=false,rxProgrammed=false;uint8_t groupMask=0;uint32_t generation=0;uint8_t key[16]={};
    uint64_t installs=0,failures=0,frames=0;
    void invalidate(){erasureRequired=erasureRequired||programmed;programmed=rxProgrammed=false;groupMask=0;generation=0;AthSecurity::wipe(key,sizeof(key));}
};
using Bus=AR9002RXEngine::Bus;
inline uint32_t le32(const uint8_t *p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
inline bool install(const Bus &bus,unsigned index,const uint8_t key[16],const uint8_t mac[6]){
    if(index>=128||!key||(mac&&!Station::unicast(mac))||!bus.write32||!bus.read32)return false;
    const auto off=base(index);uint32_t high=mac?Station::le16(mac+4):0,low=mac?le32(mac):0;
    low=(low>>1)|((high&1U)<<31);high=(high>>1)|0x8000U;
    // Key RAM latches paired 32-bit writes. Invalidate the lookup before
    // publishing key pairs and make the matching MAC valid only at the end.
    const uint32_t values[]={le32(key),Station::le16(key+4),le32(key+6),Station::le16(key+10),le32(key+12),6};
    if(!bus.write32(bus.ctx,off+24,0)||!bus.write32(bus.ctx,off+28,0))return false;
    for(unsigned i=0;i<6;++i)if(!bus.write32(bus.ctx,off+4*i,values[i]))return false;
    if(!bus.write32(bus.ctx,off+24,low)||!bus.write32(bus.ctx,off+28,high))return false;
    uint32_t actual=0;return bus.read32(bus.ctx,off+28,&actual)&&actual==high;
}
inline bool clear(const Bus &bus,unsigned index){
    if(index>=128||!bus.write32)return false;
    const auto off=base(index);
    if(!bus.write32(bus.ctx,off+24,0)||!bus.write32(bus.ctx,off+28,0))return false;
    for(unsigned i=0;i<6;++i)if(!bus.write32(bus.ctx,off+4*i,i==5?7:0))return false;
    return true;
}
} }
