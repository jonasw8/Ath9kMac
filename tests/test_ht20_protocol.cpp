#include "../Ath9kMac/Hardware/80211/Station.hpp"
#include "../Ath9kMac/Hardware/80211/BlockAck.hpp"
#include "../Ath9kMac/Hardware/80211/HTRateControl.hpp"
#include "../Ath9kMac/Hardware/TX/AMPDU.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
namespace H=Ath9k::HT20;namespace W=Ath9k::Station;
static size_t elements(uint8_t *out){
 const auto n=H::stationElements(out,128);assert(n==37);
 uint8_t params[26]={221,24,0,0x50,0xf2,2,1,1,0,0};
 for(unsigned i=0;i<4;++i){params[10+4*i]=uint8_t((i<<5)|3U);params[11+4*i]=0xa4;}
 memcpy(out+37,params,26);out[63]=61;out[64]=22;memset(out+65,0,22);out[65]=1;return 87;
}
int main(){
 {
  Ath9k::HTRateControl::State rate;assert(rate.configure(0xff,false));
  rate.submitted=128;rate.lastProbeMs=100;
  for(unsigned i=0;i<600;++i)assert(!rate.select(1500,119).probe);
  assert(rate.select(1500,120).probe);
  for(unsigned i=0;i<15;++i)assert(!rate.select(1500,200).probe);
  assert(rate.select(1500,200).probe);
 }
 for(unsigned high:{8U,15U,23U}){
  Ath9k::HTRateControl::State rate;
  const unsigned low=high==23?15:7;
  const auto mask=(1U<<high)|(1U<<low);
  assert(rate.configure(mask,true,true,true));
  Ath9k::HTRateControl::Plan p{};p.length=1200;p.used=1;p.series[0]={uint8_t(128+high),1};
  assert(rate.feedbackBatch(p,0,32,32,0,10));
  p.probe=true;
  assert(rate.feedbackBatch(p,0,0,32,0,20)&&!rate.streamFallbacks);
  p.probe=false;
  assert(rate.feedbackBatch(p,0,8,32,0,25)&&!rate.streamFallbacks);
  assert(rate.feedbackBatch(p,0,7,32,0,28)&&!rate.streamFallbacks);
  assert(rate.feedbackBatch(p,0,7,32,0,30)&&rate.streamFallbacks==1);
  for(unsigned t=31;t<280;t++){
   const auto plan=rate.select(1200,t);assert(plan.used&&rate.supported==mask);
   for(unsigned j=0;j<plan.used;++j)assert(plan.series[j].rate==128+low);
  }
  assert(rate.select(1200,280).used&&rate.usable()==mask);
  assert(rate.configure(1U<<high,false));
  assert(rate.feedbackBatch(p,0,0,32,0,500)&&!rate.streamFallbacks);
 }

 assert(H::kbps(0x80)==6500&&H::kbps(0x87)==65000&&H::kbps(0x8f)==130000&&H::kbps(0x8f,true)==144444);
 for(unsigned m=0;m<16;++m)for(unsigned size=28;size<16384;size+=31)for(bool sgi:{false,true}){
  const unsigned bits=H::kBits[m%8]*(m/8+1),ns=(8U*size+22U+bits-1U)/bits;
  const unsigned expected=32U+4U*(m/8+1)+(sgi?(ns*18+4)/5:4*ns);
  assert(H::duration(uint8_t(0x80+m),uint16_t(size),sgi)==expected);
 }
 W::State station;W::Config cfg;cfg.enabled=true;cfg.mac[0]=2;cfg.bssid[0]=4;cfg.ssid[0]='A';cfg.ssidLength=1;
 assert(station.configure(cfg));uint8_t beacon[256]={0x80};memcpy(beacon+10,cfg.bssid,6);memcpy(beacon+16,cfg.bssid,6);beacon[32]=100;beacon[34]=0x21;
 const uint8_t legacy[]={0,1,'A',1,8,0x82,0x84,0x8b,0x96,0x8c,0x98,0xb0,108,3,1,1};
 memcpy(beacon+36,legacy,sizeof(legacy));auto end=36+sizeof(legacy);end+=elements(beacon+end);
 assert(station.beacon(beacon,end,1)&&station.htRequested&&station.htPeer.ready());
 uint8_t outgoing[256];assert(station.nextManagement(outgoing,sizeof(outgoing),2)==30);
 uint8_t auth[30]={0xb0};memcpy(auth+4,cfg.mac,6);memcpy(auth+10,cfg.bssid,6);memcpy(auth+16,cfg.bssid,6);auth[26]=2;
 assert(station.managementFrame(auth,30,3));const auto assocLength=station.nextManagement(outgoing,sizeof(outgoing),4);
 assert(assocLength>60);bool advertised=false;for(size_t i=28;i<assocLength;){if(outgoing[i]==45)advertised=true;i+=2+outgoing[i+1];}assert(advertised);
 uint8_t response[256]={0x10};memcpy(response+4,cfg.mac,6);memcpy(response+10,cfg.bssid,6);memcpy(response+16,cfg.bssid,6);response[28]=7;
 const auto len=30+elements(response+30);assert(station.managementFrame(response,len,5)&&station.htActive);
 uint8_t ether[64]={};memcpy(ether+6,cfg.mac,6);ether[0]=6;ether[12]=8;
 assert(station.encapsulate(ether,sizeof(ether),outgoing,sizeof(outgoing))==84&&outgoing[0]==0x88&&outgoing[24]==0);
 ether[12]=0x88;ether[13]=0x8e;assert(station.encapsulate(ether,sizeof(ether),outgoing,sizeof(outgoing))==82&&outgoing[0]==8);
 // HT requested alone cannot turn an old or incomplete AP response into HT.
 station.phase=W::Phase::Associating;assert(station.managementFrame(response,30,6)&&!station.htActive);
 for(const bool extended:{false,true}){
  uint8_t required[256];std::memcpy(required,beacon,end);
  size_t length=end;
  if(extended){required[length++]=50;required[length++]=1;required[length++]=W::kHTMembershipSelector;}
  else required[36+12]=W::kHTMembershipSelector;
  W::State htOnly;assert(htOnly.configure(cfg)&&htOnly.beacon(required,length,1));
  assert(htOnly.htRequired&&htOnly.htRequested&&htOnly.rateCount==(extended?8:7));
  assert(htOnly.nextManagement(outgoing,sizeof(outgoing),2)==30);
  assert(htOnly.managementFrame(auth,sizeof(auth),3));
  assert(htOnly.nextManagement(outgoing,sizeof(outgoing),4)>60);
  assert(!htOnly.managementFrame(response,30,5)&&htOnly.phase==W::Phase::Backoff&&!htOnly.aid);
  htOnly.tick(1005);
  assert(htOnly.beacon(required,length,1006)&&htOnly.htRequested);
  assert(htOnly.managementFrame(auth,sizeof(auth),1007));
  assert(htOnly.managementFrame(response,len,1008)&&htOnly.htActive&&htOnly.aid==7);
  auto legacyOnly=cfg;legacyOnly.htEnabled=false;
  assert(htOnly.configure(legacyOnly)&&!htOnly.beacon(required,length,1));
  required[extended?length-1:36+12]=0xfe; // Mandatory VHT selector.
  assert(htOnly.configure(cfg)&&!htOnly.beacon(required,length,1));
 }
 uint8_t missingHT[36+sizeof(legacy)]={};
 std::memcpy(missingHT,beacon,sizeof(missingHT));
 missingHT[36+12]=W::kHTMembershipSelector;
 W::State htOnly;assert(htOnly.configure(cfg)&&!htOnly.beacon(missingHT,sizeof(missingHT),1));
 Ath9k::BlockAck::State ba;uint8_t request[9],reply[9];assert(ba.request(request,4095,1)==9);
 reply[0]=3;reply[1]=1;reply[2]=request[2];H::put16(reply+3,0);H::put16(reply+5,uint16_t(2U|(64U<<6)));H::put16(reply+7,0);
 assert(ba.response(reply,9)&&ba.tx.active&&ba.tx.window==64);
 bool changed=false;unsigned tid=0;request[2]=7;H::put16(request+3,uint16_t(3U|(5U<<2)|(64U<<6)));
 assert(ba.receiveRequest(request,9,reply,changed,tid)==9&&changed&&tid==5&&ba.rx[5].window==64);
 assert(!(H::le16(reply+5)&1U)&&!H::le16(reply+3));
 assert(ba.receiveRequest(request,9,reply,changed,tid)==9&&!changed); // idempotent ADDBA retry
 H::put16(request+3,0);assert(ba.receiveRequest(request,9,reply,changed,tid)==9&&H::le16(reply+3)==37);
 ba.reset();for(unsigned i=0;i<3;++i){assert(ba.request(request,0,1+i*201)==9);ba.waiting(202+i*201);}assert(ba.tx.disabled);
 {
  Ath9k::HTRateControl::State sampler;assert(sampler.configure(0xff,false));
  sampler.submitted=129;sampler.best=3;sampler.cursor=sampler.jumpCursor=7*4;
  const unsigned sequence[]={4,7,4,4,4,1};
  for(auto m:sequence)assert(sampler.nextSample()==4*m);
  assert(!sampler.samplePhase);
  assert(sampler.configure(1,false));sampler.submitted=129;
  assert(sampler.nextSample()==96);
 }
 Ath9k::HTRateControl::State rc;assert(rc.configure(0xffff,true));uint64_t now=1;
 for(unsigned i=0;i<800;++i){const auto p=rc.select(1500,now++);assert(p.used&&p.used<=4);assert(rc.feedback(p,0,true,0,now));}
 assert(H::kbps(uint8_t(0x80+rc.best))==130000);
 for(unsigned i=0;i<500;++i){const auto p=rc.select(1500,now++);unsigned final=0;while(final+1<p.used&&H::kbps(p.series[final].rate)>26000)++final;
  const bool ack=H::kbps(p.series[final].rate)<=26000;assert(rc.feedback(p,uint8_t(final),ack,ack?0:uint8_t(p.series[final].tries-1),now));}
 assert(H::kbps(uint8_t(0x80+rc.best))<=26000);
 for(unsigned i=0;i<1600;++i){const auto p=rc.select(1500,now++);assert(rc.feedback(p,0,true,0,now));}assert(rc.best==15);
 const uint16_t lengths[16]={1534,1534,1534,1534,1534,1534,1534,1534,1534,1534,1534,1534,1534,1534,1534,1534};
 auto plan=rc.select(1534,now);plan.probe=false;const auto layout=Ath9k::AMPDU::prepare(lengths,16,plan,16383,7,true,16);
 assert(layout.frames>=2&&layout.bytes<=16383);for(unsigned i=0;i<plan.used;++i)assert(H::duration(plan.series[i].rate,layout.bytes,true)<=4000);
 const auto normal=plan;
 rc.boundRetries(plan,layout.bytes,15,1023);
 unsigned before=0,after=0;
 for(unsigned i=0;i<plan.used;++i){before+=normal.series[i].tries;after+=plan.series[i].tries;
  assert(plan.series[i].rate==normal.series[i].rate&&plan.series[i].tries>=1);}
 assert(after<=before&&after<=13&&plan.series[plan.used-1].rate==0x80);
 rc.boundRetries(plan,layout.bytes,1023,1023);
 for(unsigned i=0;i<plan.used;++i)assert(plan.series[i].tries==1);
 const auto recovered=rc.select(1500,now+5001);
 assert(rc.stats[15].stale&&rc.best==rc.base&&recovered.used>=1);
 assert(rc.configure(1U<<7,true,true,true));
 for(unsigned i=0;i<400;++i){
  const auto p=rc.select(1500,++now);
  // An AP with an impaired extension channel ACKs the 20 MHz series only.
  unsigned final=0;while(final+1<p.used&&(p.wide(final)||p.sgi(final)))++final;
  assert(rc.feedback(p,uint8_t(final),!p.wide(final)&&!p.sgi(final),0,now));
 }
 assert(rc.bestVariant==0&&rc.bestKbps()==65000);
 assert(rc.sample(0,7).successes>0&&rc.sample(3,7).attempts>0&&rc.sample(3,7).successes==0);
 assert(Ath9k::AMPDU::acknowledged(0,4095,2)&&!Ath9k::AMPDU::acknowledged(64,0,~uint64_t(0)));
 std::puts("HT20: MCS timing, WMM, mandatory HT membership, association, QoS/EAPOL, BA windows/retries and bounded A-MPDU passed");
}
