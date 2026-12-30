#include "../Ath9kMac/Hardware/Families/AR9002/AR9287PCIePower.hpp"
#include <cassert>
#include <vector>
#include <utility>
#include <cstdio>
struct Model {uint32_t wa=0,pm=0;unsigned calls=0,fail=0,delayed=0;std::vector<std::pair<uint32_t,uint32_t>> writes;};
static bool read(void *p,uint32_t r,uint32_t *v){auto &m=*static_cast<Model *>(p);if(++m.calls==m.fail)return false;
 if(r!=0x4004&&r!=0x4014)return false;
 *v=r==0x4004?m.wa:m.pm;return true;}
static bool write(void *p,uint32_t r,uint32_t v){auto &m=*static_cast<Model *>(p);if(++m.calls==m.fail)return false;
 m.writes.emplace_back(r,v);if(r==0x4004)m.wa=v;if(r==0x4014)m.pm=v;return true;}
static void delay(void *p,uint32_t us){assert(us==1000);++static_cast<Model *>(p)->delayed;}
int main(){using namespace Ath9k::AR9287PCIePower;
 Model m;assert(run({&m,read,write,delay},false));
 const uint32_t expected[]={0x9248fd00,0x24924924,0xa8000019,0x13160820,0xe5980560,0xc01dcffd,0x1aaabe41,0xbe105554,0x43007};
 assert(m.writes.size()==12&&m.delayed==1);for(unsigned i=0;i<9;++i)assert(m.writes[i]==std::make_pair(0x4040U,expected[i]));
 assert(m.writes[9]==std::make_pair(0x4044U,0U)&&m.wa==0x004a05cb&&m.pm==0x80000);
 auto calls=m.calls;assert(run({&m,read,write,delay},true));assert((m.wa&0xc0U)==0&&!(m.pm&0x80000U));
 for(unsigned fault=1;fault<=calls;++fault){Model x;x.fail=fault;assert(!run({&x,read,write,delay},false));}
 for(uint32_t poison:{0xffffffffU,0xdeadbeefU,0xbaadf00dU,0xfeeefeeeU}){Model x;x.wa=poison;assert(!run({&x,read,write,delay},false)&&x.writes.empty());}
 puts("AR9287 PCIe: Linux SerDes/CLKREQ serial sequence, D0/D3 WA and L1 masks, poisoned reads and every transaction fault passed");
}
