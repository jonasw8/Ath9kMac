#include "../Ath9kMac/Hardware/80211/Station.hpp"
#include "../Ath9kMac/Hardware/80211/LegacyRateControl.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
namespace P=Ath9k::LegacyTXPolicy;
namespace W=Ath9k::Station;
namespace R=Ath9k::LegacyRateControl;
int main(){
 const uint8_t basic[]={0x82,0x84,0x8b,0x96,0x8c,0x98,0xb0,108};
 assert(P::responseRate(basic,8,0x0c)==0x09&&P::ackDuration(basic,8,0x0c,false)==44);
 assert(P::responseRate(basic,8,0x0b)==0x0b&&P::ackDuration(basic,8,0x0b,false)==60);
 assert(P::ackDuration(basic,8,0x1b,true)==314&&P::ackDuration(basic,8,0x18,true)==116);
 assert(P::hardwareRate(0x18,true)==0x1c&&P::kbps(0x1c)==11000);
 assert(P::hardwareRate(0x1b,true)==0x1b&&P::hardwareRate(0x0c,true)==0x0c);
 // Independent equations from Linux hw.c, with length INCLUDING FCS.
 for(unsigned i=0;i<P::count;++i)for(unsigned bytes=28;bytes<=2052;bytes+=13)for(bool shortPreamble:{false,true}){
  const unsigned rate=P::values[i]*500U,bits=8U*bytes;
  const unsigned expected=P::codes[i]>=0x18?10U+(shortPreamble&&P::codes[i]!=0x1b?96U:192U)+bits*1000U/rate:
      36U+4U*((22U+bits+rate*4U/1000U-1U)/(rate*4U/1000U));
  assert(P::duration(P::codes[i],uint16_t(bytes),shortPreamble)==expected);
 }
 W::State s;W::Config c;c.enabled=true;c.mac[0]=2;c.bssid[0]=4;c.ssid[0]='A';c.ssidLength=1;assert(s.configure(c));
 uint8_t beacon[128]={0x80};W::copy(beacon+10,c.bssid,6);W::copy(beacon+16,c.bssid,6);beacon[32]=100;beacon[34]=0x21;
 const uint8_t ies[]={0,1,'A',1,8,0x82,0x84,0x8b,0x96,0x8c,0x98,0xb0,108,3,1,1,42,1,2};
 W::copy(beacon+36,ies,sizeof(ies));assert(s.beacon(beacon,36+sizeof(ies),1)&&s.erpProtection&&s.shortPreamble());
 s.phase=W::Phase::Associated;s.dataRate=0x0c;
 uint8_t ether[64]={},out[128];ether[0]=6;ether[12]=8;W::copy(ether+6,c.mac,6);
 assert(s.encapsulate(ether,sizeof(ether),out,sizeof(out))&&W::le16(out+2)==44);
 s.dataRate=0x1b;assert(s.encapsulate(ether,sizeof(ether),out,sizeof(out))&&W::le16(out+2)==314);
 beacon[36+sizeof(ies)-1]=6;assert(s.beacon(beacon,36+sizeof(ies),2)&&s.erpProtection&&!s.shortPreamble());
 beacon[36+sizeof(ies)-1]=0;assert(s.beacon(beacon,36+sizeof(ies),3)&&!s.erpProtection&&s.shortPreamble());
 // Probability must estimate successes / attempts. The former per-packet
 // EWMA reported 52.8% for this 33.3% link.
 R::State rc;const uint8_t rates[]={2,108};assert(rc.configure(rates,2,0x1b));
 R::Plan plan;plan.used=1;plan.length=1500;plan.series[0]={0x0c,2};
 for(unsigned i=0;i<1000;++i){assert(rc.feedback(plan,0,false,1));assert(rc.feedback(plan,0,true,0));}
 const auto &v=rc.stats[11];assert(v.attempts==3000&&v.successes==1000&&v.bytes==1500000&&v.windows);
 assert(v.probability>315&&v.probability<370);
 const auto idle=v.lastFeedbackMs+6000;const auto refresh=rc.select(1500,idle);
 assert(v.stale&&v.probability<=256&&refresh.probe&&refresh.series[0].rate==0x0c&&refresh.series[0].tries==1);
 assert(rc.feedback(refresh,0,true,0,idle+1)&&!v.stale&&v.probability>=512);
 std::puts("Legacy TX policy: Linux full-rate duration equations, basic/mandatory ACK rates, short preamble, dynamic ERP, corrected attempt-weighted probability, time windows and stale-evidence ageing passed");
}
