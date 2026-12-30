#include <cassert>
#include <cstdio>
#include <map>
#include "AR9287Fixtures.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287ADCDC.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287Regulatory.hpp"
#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include "../Ath9kMac/Hardware/80211/HT20.hpp"
static std::map<uint32_t,uint32_t> regs;
static bool read(void*,uint32_t a,uint32_t *v){*v=regs[a];return true;}
static bool write(void*,uint32_t a,uint32_t v){regs[a]=v;return true;}
int main(){using namespace Ath9k;
 for(unsigned ch=1;ch<=13;++ch)for(int8_t side:{-1,1}){
  ChannelSpec spec{uint8_t(ch),side};auto decision=Regulatory::decide(0x809c,"BR",spec,20);
  assert((decision.result==Regulatory::Result::Ready)==spec.valid());
  if(spec.valid()){assert(spec.centerMHz()==spec.controlMHz()+10*side);assert(spec.mask()&(1U<<(spec.extensionChannel()-1)));}
 }
 assert(Regulatory::decide(0x8348,"BR",ChannelSpec{9,1},20).result!=Regulatory::Result::Ready); // Extension 13 exceeds US EEPROM.
 auto b=calibratedBoard();b.regulatoryDomain[0]=0x809c;b.ht40Count=3;for(unsigned i=0;i<3;++i){b.ht40[i]=b.ht20[i];b.ctl[i].index=0x30|(i==0?1:i==1?2:5);}
 b.ctl[3]=b.ctl[2];b.ctl[3].index=0x37;b.ctlCount=4;
 Regulatory::Decision d;AR9287PowerControl::Plan plan;
 assert(AR9287Regulatory::prepare(b,"BR",1,20,d,plan,1)==Regulatory::Result::Ready&&plan.ctlCount==6);
 b.opCapFlags|=8;assert(AR9287Regulatory::prepare(b,"BR",1,20,d,plan,1)!=Regulatory::Result::Ready&&!plan.registers.count);
 AR9287ADCDC::State state;AR9002PHYCalibrator::Bus bus{nullptr,read,write,nullptr,nullptr};
 assert(AR9287ADCDC::begin(bus,100,state)&&regs[0x99f0]==2);assert(AR9287ADCDC::poll(bus,101,state)==AR9287ADCDC::Progress::Pending);
 regs[0x9920]&=~0x10000U;
 for(unsigned chain=0;chain<2;++chain){const auto delta=chain*0x1000;regs[0x9c10+delta]=1000;regs[0x9c14+delta]=40000;regs[0x9c18+delta]=10000;regs[0x9c1c+delta]=50000;regs[0x99b4+delta]=0x40000555;}
 assert(AR9287ADCDC::poll(bus,102,state)==AR9287ADCDC::Progress::Complete&&state.valid&&!state.pending&&regs[0x99f0]==0);
 assert(regs[0x99b4]==(0xc0000555U|(2U<<21)|(510U<<12)));assert(regs[0xa9b4]==(0x40000555U|(2U<<21)|(510U<<12)));
 assert(AR9287ADCDC::begin(bus,200,state));assert(AR9287ADCDC::poll(bus,30200,state)==AR9287ADCDC::Progress::Failed&&state.timeouts==1);
 assert(AR9287ADCDC::abort(bus,state)&&!state.pending&&!(regs[0x9920]&0x10000));
 AR9002TX::Parameters tx;tx.bufferDMA=0x1000;tx.length=100;tx.rate=0x87;tx.wide=true;tx.shortGI=true;
 AR9002TX::Descriptor image;assert(AR9002TX::build(image,tx));assert((image.control[7]&1U)!=0);assert(HT20::kbps(0x8f,false,true)==270000);
 puts("HT40: country/EEPROM secondary intersection, 6 CTL domains, EEPROM disable, ADC-DC coefficients/timeout/abort and width descriptor passed");
}
