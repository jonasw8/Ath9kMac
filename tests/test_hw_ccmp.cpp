#include <cassert>
#include <cstring>
#include <map>
#include <vector>
#include <cstdio>
#include "../Ath9kMac/Hardware/TX/AR9287KeyCache.hpp"
#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include "../Ath9kMac/Hardware/80211/CCMP.hpp"
using namespace Ath9k;
static std::map<uint32_t,uint32_t> regs;static std::vector<std::pair<uint32_t,uint32_t>> writes;static unsigned fail=0;
static bool read(void*,uint32_t o,uint32_t *v){*v=regs[o];return true;}
static bool write(void*,uint32_t o,uint32_t v){writes.push_back({o,v});if(fail&&writes.size()==fail)return false;regs[o]=v;return true;}
int main(){uint8_t key[16];for(unsigned i=0;i<16;++i)key[i]=i;const uint8_t mac[]={2,0,0,0,0,1};
 AR9002RXEngine::Bus bus{nullptr,read,write,nullptr,nullptr};assert(AR9287KeyCache::install(bus,4,key,mac));
 assert(writes.size()==10&&writes[0].first==0x8898&&writes[1].first==0x889c&&!writes[1].second);
 assert(writes[2].second==0x03020100&&writes[3].second==0x0504&&writes[7].second==6&&writes[9].second&0x8000);
 for(unsigned i=1;i<=10;++i){writes.clear();fail=i;assert(!AR9287KeyCache::install(bus,4,key,mac));}fail=0;writes.clear();assert(AR9287KeyCache::clear(bus,4));assert(regs[0x8894]==7&&regs[0x889c]==0);
 uint8_t frame[128]={};frame[0]=8;frame[1]=1;memcpy(frame+4,mac,6);memcpy(frame+10,mac,6);memcpy(frame+16,mac,6);memset(frame+24,0x5a,20);
 CCMP::State state;state.pairwise.install(key,0);uint8_t software[128],hardware[128];auto n=CCMP::encrypt(state,frame,44,software,sizeof(software));state.txPN=0;
 assert(CCMP::hardwareFrame(state,frame,44,hardware,sizeof(hardware))==52&&n==60&&state.txPN==1);
 assert(!memcmp(hardware,software,32)&&!memcmp(hardware+32,frame+24,20));
 AR9002TX::Parameters p;p.length=52;p.bufferDMA=0x1000;p.rate=0x0c;p.hardwareCCMP=true;p.keyIndex=4;
 AR9002TX::Descriptor ds;assert(AR9002TX::build(ds,p));assert((ds.control[0]&4095)==64);assert(ds.control[0]&0x40000000);assert((ds.control[1]&(0x7fU<<13))==(4U<<13));assert((ds.control[6]&0x0c000000)==0x08000000);
 puts("Hardware CCMP: Linux key-RAM paired ordering, every install write failure, key erasure, PN/IV split and AES descriptor fields passed");
}
