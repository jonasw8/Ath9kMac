#include "../Ath9kMac/Hardware/80211/TXAMSDU.hpp"
#include "../Ath9kMac/Hardware/80211/RXData.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
static unsigned received=0;
static void delivered(void *,const uint8_t *p,size_t n){assert(n>=14&&p[12]==8);++received;}
int main(){
 using namespace Ath9k;Station::State s;Station::Config cfg;cfg.mac[0]=2;cfg.bssid[0]=4;cfg.ssid[0]='A';cfg.ssidLength=1;
 assert(s.configure(cfg));s.phase=Station::Phase::Associated;s.htActive=true;
 uint8_t raw[8][1534],ether[1514]={},out[2048],scratch[1514];const uint8_t *frames[8];uint16_t lengths[8];
 memcpy(ether,cfg.bssid,6);memcpy(ether+6,cfg.mac,6);ether[12]=8;
 for(unsigned size=14;size<500;size+=7)for(unsigned count=2;count<=8;++count){
  size_t expected=26;for(unsigned i=0;i<count;++i){frames[i]=raw[i];lengths[i]=uint16_t(s.encapsulate(ether,size,raw[i],sizeof(raw[i])));
   if(i)expected=26+((expected-26+3)&~size_t(3));
   expected+=size+8;}
  memset(out,0x5a,sizeof(out));const auto n=TXAMSDU::build(frames,lengths,count,out,sizeof(out));
  if(expected>TXAMSDU::kMaximumPlaintext){assert(!n&&out[0]==0x5a);continue;}
  assert(n==expected&&out[24]&0x80U);out[1]=2;memcpy(out+10,cfg.bssid,6);
  received=0;assert(RXData::amsdu(out,n,cfg.bssid,cfg.bssid,scratch,nullptr,delivered)&&received==count);
 }
 lengths[0]=lengths[1]=uint16_t(s.encapsulate(ether,100,raw[0],1534));memcpy(raw[1],raw[0],lengths[0]);
 frames[0]=raw[0];frames[1]=raw[1];raw[1][24]=6;assert(!TXAMSDU::build(frames,lengths,2,out,sizeof(out)));
 raw[1][24]=0;raw[1][1]|=0x40;assert(!TXAMSDU::build(frames,lengths,2,out,sizeof(out)));
 puts("TX A-MSDU: bounded two-pass builder, body-relative padding, same receiver/TID, encrypted/nested rejection and RX parser roundtrip passed");
}
