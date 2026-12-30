#include "../Ath9kMac/Hardware/Families/AR9002/AR9287StationPower.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
namespace PS=Ath9k::PowerSave;
namespace HW=Ath9k::AR9287StationPower;
static size_t beacon(uint8_t *p,unsigned aid,bool pending=false){
 std::memset(p,0,96);p[0]=0x80;p[32]=100;
 const uint64_t tsf=1024000;for(unsigned i=0;i<8;++i)p[24+i]=uint8_t(tsf>>(i*8));
 const unsigned octet=aid/8,first=octet&~1U;
 const uint8_t tim[]={5,5,1,2,uint8_t(first),0,0};std::memcpy(p+36,tim,sizeof(tim));
 if(pending)p[41+octet-first]|=uint8_t(1U<<(aid&7U));
 return 43;
}
struct Fake {
 uint32_t regs[0x8244/4]={};unsigned writes=0,failWrite=0,delayed=0;bool wakeable=true,rollover=false;
 static bool read(void *ctx,uint32_t off,uint32_t *v){auto &f=*static_cast<Fake *>(ctx);
  if(off>=sizeof(f.regs))return false;
  *v=f.regs[off/4];if(f.rollover&&off==0x804c){f.regs[0x8050/4]=1;f.regs[0x804c/4]=3;f.rollover=false;}return true;}
 static bool write(void *ctx,uint32_t off,uint32_t v){auto &f=*static_cast<Fake *>(ctx);
  if(off>=sizeof(f.regs)||++f.writes==f.failWrite)return false;
  f.regs[off/4]=v;if(off==0x704c&&v==2)f.regs[0x7044/4]=1;
  if(off==0x704c&&(v&1)&&f.wakeable)f.regs[0x7044/4]=2;
  return true;}
 static void delay(void *ctx,uint32_t us){static_cast<Fake *>(ctx)->delayed+=us;}
 HW::Bus bus(){return {this,read,write,nullptr,delay};}
};
int main(){
 uint8_t p[96];PS::Beacon b;PS::Schedule s;
 const unsigned aids[]={1,7,8,127,2007};for(unsigned aid:aids){
  auto n=beacon(p,aid,true);assert(PS::observe(p,n,aid,2412,7,100,b)&&b.valid&&b.unicast&&!b.multicast);
  assert(PS::observe(p,n,aid==2007?1:2007,2412,7,100,b)&&!b.unicast);
 }
 const auto n=beacon(p,7);assert(PS::observe(p,n,7,2412,7,100,b));
 assert(PS::schedule(b,1024000+123,110,2412,7,s));
 assert(s.nextTBTT==1126400&&s.nextTIM==1123328&&s.nextDTIM==1123328&&s.interval==102400&&s.dtimPeriod==204800);
 assert(!PS::schedule(b,1024000,110,2417,7,s)&&!PS::schedule(b,1024000,110,2412,8,s));
 assert(!PS::schedule(b,1024000,306,2412,7,s)&&!PS::schedule(b,1023999,110,2412,7,s));
 auto edge=b;edge.tsf=UINT64_MAX-200000;edge.dtimCount=0;edge.dtimPeriod=255;
 assert(!PS::schedule(edge,edge.tsf,110,2412,7,s));
 edge=b;edge.tsf=0xfffffff0ULL;assert(PS::schedule(edge,edge.tsf+16,110,2412,7,s));
 assert(s.nextTBTT<102400&&s.nextTIM==uint32_t(s.nextTBTT-3072));
 for(unsigned length=0;length<n;++length){PS::Beacon untouched=b;
  assert(!PS::observe(p,length,7,2412,7,100,untouched));assert(untouched.valid==b.valid&&untouched.tsf==b.tsf);}
 p[39]=0;assert(!PS::observe(p,n,7,2412,7,100,b));beacon(p,7);p[38]=2;
 assert(!PS::observe(p,n,7,2412,7,100,b));beacon(p,7);p[38]=0;p[40]|=1;
 assert(PS::observe(p,n,7,2412,7,100,b)&&b.multicast);
 PS::State state;state.reset(true);state.activity(100);
 assert(state.wanted(299,false,true)==PS::Null::None&&state.wanted(300,false,true)==PS::Null::Enter);
 assert(state.wanted(300,true,true)==PS::Null::None&&state.wanted(300,false,false)==PS::Null::None);
 state.queued(PS::Null::Enter,300);assert(state.blocksData()&&state.phase==PS::Phase::Entering);
 state.completed(PS::Null::Enter,true,301);assert(state.phase==PS::Phase::Dozing&&state.entries==1);
 assert(state.wanted(302,true,true)==PS::Null::Exit);state.queued(PS::Null::Exit,302);
 state.completed(PS::Null::Exit,true,303);assert(!state.blocksData()&&state.exits==1);
 for(unsigned i=0;i<3;++i){state.queued(PS::Null::Exit,304+i);state.completed(PS::Null::Exit,false,304+i);}
 assert(state.phase==PS::Phase::Failed&&state.failures==3);
 // Constants follow Linux's AR9287 !AUTOSLEEP branch. Every partial write
 // failure is terminal; no analog rollback or DMA operation is attempted.
 assert(PS::observe(p,n,7,2412,7,100,b)&&PS::schedule(b,1024000,110,2412,7,s));
 std::unique_ptr<Ath9k::RegisterPlan> plan(new Ath9k::RegisterPlan);assert(HW::plan(s,*plan));
 for(unsigned failure=1;failure<=plan->count;++failure){Fake f;f.failWrite=failure;assert(!HW::program(f.bus(),*plan)&&f.writes==failure);}
 Fake f;assert(HW::program(f.bus(),*plan));assert(f.regs[0x80d4/4]==((80U<<21)|0x80000)&&f.regs[0x80d8/4]==(1U<<21));
 assert((f.regs[0x8240/4]&0x31)==0x31&&f.regs[0x813c/4]==0x4240);
 f.regs[0x8004/4]=0x1234;assert(HW::doze(f.bus())&&f.regs[0x704c/4]==2&&f.regs[0x8004/4]==0x41234);
 assert(HW::wake(f.bus())&&f.regs[0x7044/4]==2&&HW::clearPM(f.bus())&&f.regs[0x8004/4]==0x1234);
 f.wakeable=false;f.regs[0x7044/4]=1;assert(!HW::wake(f.bus())&&f.delayed==10000);
 f.regs[0x804c/4]=UINT32_MAX;f.rollover=true;uint64_t tsf=0;assert(HW::tsf(f.bus(),tsf)&&tsf==0x100000003ULL);
 std::puts("Station PS: bounded TIM/DTIM/AID, TSF wrap/overflow/epoch, ACK-gated transitions and AR9287 timers/wake fault paths passed");
}
