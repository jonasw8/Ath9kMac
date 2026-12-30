#include "../Ath9kMac/Hardware/Families/AR9002/AR9002ANI.hpp"
#include <cassert>
#include <map>
#include <cstdio>
namespace A=Ath9k::AR9002ANI;
struct HW{std::map<uint32_t,uint32_t> regs;uint32_t fail=0;
 static bool read(void *p,uint32_t r,uint32_t *v){auto &h=*static_cast<HW *>(p);if(r==h.fail)return false;*v=h.regs[r];return true;}
 static bool write(void *p,uint32_t r,uint32_t v){auto &h=*static_cast<HW *>(p);if(r==h.fail)return false;h.regs[r]=v;return true;}
 A::Bus bus(){return {this,read,write,nullptr,nullptr};}
};
int main(){HW h;h.regs[0x9868]=0x12340011;h.regs[0x986c]=0x05670001;h.regs[0x99c0]=0xf0010020;A::State s;
 assert(A::initialize(h.bus(),s,0));assert(h.regs[0x8130]==0x20000&&h.regs[0x8138]==0x2000000);
 for(unsigned ofdm=0;ofdm<10;++ofdm)for(unsigned cck=0;cck<9;++cck){const auto p=A::controls(s,uint8_t(ofdm),uint8_t(cck),50);
  assert(p.count==7);const unsigned step[]={0,1,2,2,3,4,5,6,7,8};const unsigned spur[]={0,1,2,3,4,5,6,7,7,7};
  assert((p.entries[0].bits>>12)==2*(step[ofdm]>cck?step[ofdm]:cck));assert((p.entries[2].bits>>1)==2*(spur[ofdm]+1));
  assert(p.entries[4].bits==((ofdm<8?s.high:0x7ffe001f)&0x7ffe001f));
 }
 h.regs[0x80f8]=44000000;h.regs[0x812c]=1000;assert(A::monitor(h.bus(),s,1000,44,50)==A::Result::Adjusted&&s.ofdm==4);
 h.regs[0x80f8]=44000000;h.regs[0x8134]=1000;assert(A::monitor(h.bus(),s,2000,44,5)==A::Result::Adjusted&&s.cck==3);
 h.regs[0x80f8]=44000000;assert(A::monitor(h.bus(),s,3000,44,5)==A::Result::Adjusted&&s.ofdm==3);
 h.fail=0x812c;assert(A::monitor(h.bus(),s,4000,44,5)==A::Result::ReadFailure&&h.regs[0x0040]==0);
 std::puts("ANI: 90 Linux level combinations, firstep/spur/weak controls, old-family thresholds, listen time and freeze cleanup passed");
}
