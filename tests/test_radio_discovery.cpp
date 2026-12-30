#include "../Ath9kMac/Hardware/80211/RadioDiscovery.hpp"
#include <cassert>
#include <initializer_list>
#include <cstring>
#include <cstdio>
using namespace Ath9k::RadioDiscovery;
static size_t frame(uint8_t *p){memset(p,0,256);p[0]=0x80;p[16]=2;p[21]=9;p[32]=100;
 const uint8_t ies[]={0,3,'A',0xc3,0xa9,3,1,13,37,3,1,12,2,5,4,0,2,1,0};
 memcpy(p+36,ies,sizeof(ies));return 36+sizeof(ies);}
int main(){
 {
  const uint8_t split[]={'B','R',' ',1,1,10,6,1,5,0};
  for(unsigned size:{6U,7U,9U,10U}){
   PowerHint h;h.decode(split,size,1,0);
   assert(bool(h.country[0])==(size==6||size==10));
  }
  uint8_t b[256];const auto len=frame(b);memcpy(b+10,b+16,6);b[35]=0x10;
  const uint8_t ie[]={7,6,'B','R',' ',1,13,10,32,1,5,150,6,0,0x40,0x96,0,3,0};
  memcpy(b+len,ie,sizeof(ie));Announcement ann;
  assert(parse(b,len+sizeof(ie),13,40,10,ann));
  assert(!ann.invalidPower&&ann.power.ceiling==10&&ann.nextPower.ceiling==10);
  ann.constrainLocalPower("BR");assert(ann.power.ceiling==6);
  b[len+17]=14;assert(parse(b,len+sizeof(ie),13,40,10,ann));
  ann.constrainLocalPower("BR");assert(ann.power.ceiling==10);
  b[len+10]=10;assert(parse(b,len+sizeof(ie),13,40,10,ann)&&!ann.power.ceiling);
  b[0]=0x50;assert(parse(b,len+sizeof(ie),13,40,10,ann)&&!ann.power.ceiling);
  memcpy(b+len,ie+11,8);assert(parse(b,len+8,13,40,10,ann));
  ann.constrainLocalPower("BR");assert(ann.power.ceiling==6&&ann.power.sameCountry("BR"));
  b[len+6]=255;assert(parse(b,len+8,13,40,10,ann));
  ann.constrainLocalPower("BR");assert(!ann.power.ceiling);
  // A malformed/duplicate DTPC must not erase an independent Country cap.
  b[0]=0x80;memcpy(b+len,ie,sizeof ie);memcpy(b+len+sizeof ie,ie+11,8);
  assert(parse(b,len+sizeof ie+8,13,40,10,ann)&&ann.invalidPower&&ann.dtpc==255);
  ann.constrainLocalPower("BR");assert(ann.power.ceiling==10&&ann.power.incomplete);
  // Conversely an ambiguous Country IE may not suppress a valid DTPC.
  memcpy(b+len+sizeof ie,ie,8);
  assert(parse(b,len+sizeof ie+8,13,40,10,ann)&&ann.invalidPower&&ann.dtpc==6);
  ann.constrainLocalPower("BR");
  assert(ann.power.ceiling==6&&ann.power.incomplete&&!ann.power.replaces(0));
  // Omission and expiry alone never authorize a power increase.
  PowerHint low=ann.power,high;
  high.decode(ie+2,6,13,0);
  assert(!high.replaces(low.sources));high.retain(low);
  assert(high.ceiling==6&&high.sources==(PowerHint::Country|PowerHint::DTPC));
  const uint8_t other[]={7,6,'B','R',' ',1,1,10,32,1,1,150,6,0,0x40,0x96,0,4,0};
  memcpy(b+len,other,sizeof other);
  assert(parse(b,len+sizeof other,13,40,10,ann)&&ann.invalidPower);
  ann.constrainLocalPower("BR");assert(ann.power.ceiling==8);
  b[10]^=2;assert(parse(b,len+sizeof other,13,40,10,ann)&&ann.dtpc==255);
  ann.constrainLocalPower("BR");assert(!ann.power.country[0]);
  uint8_t action[40]={0xd0};action[25]=4;action[26]=37;action[27]=3;action[28]=1;action[29]=6;
  SwitchAction sw;
  assert(sw.parse(action,31)&&sw.target==6&&sw.quiet&&!sw.publicOnly);
  assert(!sw.parse(action,30));action[28]=2;assert(!sw.parse(action,31));
  action[24]=4;action[26]=1;action[27]=81;action[28]=6;action[29]=1;
  assert(sw.parse(action,30)&&sw.publicOnly&&sw.target==6);
  action[27]=0;assert(!sw.parse(action,30));
  assert(!switchDelayMs(0,100)&&!switchDelayMs(1,100)&&switchDelayMs(4,100)==308);
 }
 assert(signalDbm(41)==-54&&signalDbm(14)==-81&&signalDbm(9)==-86);
 assert(signalDbm(0)==-95&&signalDbm(-128)==-128&&signalDbm(127)==0);
 uint8_t p[256];size_t n=frame(p);Announcement a;
 assert(parse(p,n,13,-52,1000,a)&&a.bss.channel==13&&a.bss.ssid[1]==0xc3&&a.bss.ssid[2]==0xa9);
 for(auto byte:a.bss.reserved)assert(!byte);
 assert(a.csa&&a.quiet&&a.nextChannel==12&&a.count==2&&a.tim&&a.dtimPeriod==2&&a.multicast);
 assert(!parse(p,n,12,-52,1000,a)&&a.adjacent);
 assert(parse(p,41,13,-52,1000,a)&&a.missingChannel&&(a.bss.flags&Ath9kBSSChannelProvisional));
 {
  Cache observed;observed.observe(a.bss);assert(observed.provisional(p+16,1000));
  Ath9kControlRequest q={};q.ssidLength=3;memcpy(q.ssid,a.bss.ssid,3);
  assert(!observed.best(q,8191,1000));
  assert(parse(p,n,13,-53,1001,a));observed.observe(a.bss);assert(observed.best(q,8191,1001));
  assert(parse(p,41,12,-40,1002,a));unsigned slot=0;observed.observe(a.bss,&slot);
  assert(slot==observed.capacity&&observed.entries[0].channel==13&&observed.entries[0].seenMs==1001);
  const uint8_t extended[]={60,4,1,81,12,2};memcpy(p+n,extended,sizeof(extended));
  assert(parse(p,n+6,13,-52,1003,a)&&a.csa&&a.quiet&&a.nextChannel==12&&a.count==2);
  p[n+4]=11;assert(!parse(p,n+6,13,-52,1004,a)); // conflicting targets
  memcpy(p+44,extended,6);p[49]=0;assert(parse(p,50,13,-52,1005,a)&&a.csa&&!a.count);
  p[47]=115;assert(!parse(p,50,13,-52,1005,a)); // class mismatch
  n=frame(p);
 }
 for(size_t i=0;i<n;++i)(void)parse(p,i,13,-50,1000,a);
 n=frame(p);p[n++]=0;p[n++]=1;p[n++]='x';assert(!parse(p,n,13,-50,1000,a));
 n=frame(p);p[34]=0x10;assert(parse(p,n,13,-50,1000,a)&&a.bss.security==Ath9kUnsupportedSecurity&&
    (a.bss.flags&Ath9kBSSLegacyPrivacy));
 const uint8_t wpa[]={221,22,0,0x50,0xf2,1,1,0,0,0x50,0xf2,2,1,0,0,0x50,0xf2,2,1,0,0,0x50,0xf2,2};
 memcpy(p+n,wpa,sizeof(wpa));
 assert(parse(p,n+sizeof(wpa),13,-50,1000,a)&&a.bss.security==Ath9kUnsupportedSecurity&&
    (a.bss.flags&Ath9kBSSWPA1)&&(a.bss.flags&Ath9kBSSTKIP)&&!(a.bss.flags&Ath9kBSSLegacyPrivacy));
 const uint8_t rsn[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
 memcpy(p+n,rsn,sizeof(rsn));n+=sizeof(rsn);assert(parse(p,n,13,-50,1000,a)&&a.bss.security==Ath9kWPA2PSK&&
    (a.bss.flags&Ath9kBSSRSNPSK)&&(a.bss.flags&Ath9kBSSCCMP));
 p[n-2]=0xc0;
 assert(parse(p,n,13,-50,1000,a)&&a.bss.security==Ath9kUnsupportedSecurity&&
    (a.bss.flags&Ath9kBSSRSNPSK)&&(a.bss.flags&512U));
 p[n-3]=8;
 assert(parse(p,n,13,-50,1000,a)&&(a.bss.flags&64U)&&!(a.bss.flags&Ath9kBSSRSNPSK));
 p[n-3]=18;
 assert(parse(p,n,13,-50,1000,a)&&(a.bss.flags&Ath9kBSSOWE)&&!(a.bss.flags&64U));
 p[n-3]=12;
 assert(parse(p,n,13,-50,1000,a)&&(a.bss.flags&Ath9kBSSSuiteB)&&!(a.bss.flags&128U));
 p[n-3]=2;p[n-15]=8;
 assert(parse(p,n,13,-50,1000,a)&&(a.bss.flags&Ath9kBSSGCMP)&&!(a.bss.flags&Ath9kBSSRSNPSK));
 p[n-16]=1; // Foreign group selector cannot be offered as a usable cipher.
 assert(parse(p,n,13,-50,1000,a)&&a.bss.security==Ath9kUnsupportedSecurity);
 memcpy(p+n-sizeof(rsn),rsn,sizeof(rsn));p[n-21]++;p[n]=0;
 assert(parse(p,n+1,13,-50,1000,a)&&(a.bss.flags&Ath9kBSSInvalidSecurityIE)&&!(a.bss.flags&Ath9kBSSRSNPSK));
 memcpy(p+n-sizeof(rsn),rsn,sizeof(rsn));assert(parse(p,n,13,-50,1000,a)&&a.bss.security==Ath9kWPA2PSK);
    {
        uint8_t mixed[256];const size_t start=frame(mixed);mixed[34]=0x10;
        const uint8_t suites[]={48,24,1,0,0,15,172,4,2,0,0,15,172,2,0,15,172,4,1,0,0,15,172,2,0,0};
        memcpy(mixed+start,suites,sizeof(suites));
        const auto end=start+sizeof(suites);
        constexpr auto groupMask=Ath9kBSSRSNGroupCCMP|Ath9kBSSRSNGroupTKIP;
        constexpr auto pairwiseMask=Ath9kBSSRSNPairwiseCCMP|Ath9kBSSRSNPairwiseTKIP;
        Announcement mixedAP;
        assert(parse(mixed,end,13,-50,1000,mixedAP)&&mixedAP.bss.security==Ath9kWPA2PSK);
        assert((mixedAP.bss.flags&groupMask)==Ath9kBSSRSNGroupCCMP&&(mixedAP.bss.flags&pairwiseMask)==pairwiseMask);
        assert(mixedAP.bss.flags&Ath9kBSSRSNPSK);
        mixed[start+7]=2;
        assert(parse(mixed,end,13,-50,1000,mixedAP)&&mixedAP.bss.security==Ath9kUnsupportedSecurity);
        assert((mixedAP.bss.flags&groupMask)==Ath9kBSSRSNGroupTKIP&&(mixedAP.bss.flags&pairwiseMask)==pairwiseMask);
        assert(!(mixedAP.bss.flags&Ath9kBSSRSNPSK));
        assert(parse(mixed,end,13,-50,1000,mixedAP,true)&&mixedAP.bss.security==Ath9kWPA2PSK);
        mixed[end-2]=0xc0; // PMF required.
        assert(parse(mixed,end,13,-50,1000,mixedAP,true)&&mixedAP.bss.security==Ath9kUnsupportedSecurity);
        mixed[end-2]=0;
        mixed[end-3]=1; // EAP only.
        assert(parse(mixed,end,13,-50,1000,mixedAP,true)&&mixedAP.bss.security==Ath9kUnsupportedSecurity);
        mixed[end-3]=8; // SAE only.
        assert(parse(mixed,end,13,-50,1000,mixedAP,true)&&mixedAP.bss.security==Ath9kUnsupportedSecurity);
        mixed[end-3]=2;
        mixed[start+17]=2; // No individual CCMP suite.
        assert(parse(mixed,end,13,-50,1000,mixedAP,true)&&mixedAP.bss.security==Ath9kUnsupportedSecurity);
        memcpy(mixed+start,rsn,sizeof(rsn));
        mixed[start+13]=2;
        assert(parse(mixed,start+sizeof(rsn),13,-50,1000,mixedAP)&&mixedAP.bss.security==Ath9kUnsupportedSecurity);
        assert((mixedAP.bss.flags&groupMask)==Ath9kBSSRSNGroupCCMP&&(mixedAP.bss.flags&pairwiseMask)==Ath9kBSSRSNPairwiseTKIP);
    }
 Cache cache;cache.observe(a.bss);auto other=a.bss;other.bssid[5]=10;other.rssi=-40;other.channel=12;cache.observe(other);
 Ath9kControlRequest q={};q.ssidLength=a.bss.ssidLength;q.security=Ath9kWPA2PSK;memcpy(q.ssid,a.bss.ssid,q.ssidLength);
 assert(cache.best(q,0x1fff,1000)->channel==12);assert(cache.best(q,1U<<12,1000)->channel==13);
 assert(!cache.best(q,0x1fff,32000));q.security=Ath9kOpen;assert(!cache.best(q,0x1fff,1000));
 for(unsigned i=0;i<100;++i){other.bssid[4]=uint8_t(i);other.seenMs=i+1000;cache.observe(other);}
 assert(cache.count>=100);
 for(unsigned size: {32U,33U,40U,80U,128U,129U}){
     cache.clear();
     for(unsigned i=0;i<size;++i){other.bssid[4]=uint8_t(i);other.seenMs=i+1000;cache.observe(other);}
     Ath9kControlReply first={};first.generation=2;first.scanSerial=3;first.requestSerial=1;
     first.country[0]='B';first.country[1]='R';
     unsigned total=0;bool seen[256]={};
     for(unsigned page=0;page<4;++page){
         Ath9kControlRequest cursor={};
         if(page)Ath9kRequestScanPage(&cursor,&first,page);
         assert(Ath9kReadScanPage(&cursor,0,2,3,1,"BR")==int(page));
         if(page){
             assert(Ath9kReadScanPage(&cursor,0,2,4,1,"BR")==-2);
             assert(Ath9kReadScanPage(&cursor,0,2,3,1,"US")==-2);
             assert(Ath9kReadScanPage(&cursor,0,3,3,1,"BR")==-2);
             assert(Ath9kReadScanPage(&cursor,0,2,3,2,"BR")==-2);
         }
         Ath9kControlReply result={};cache.page(result,page);
         assert(result.networkCount<=32);
         for(unsigned i=0;i<result.networkCount;++i){
             const auto id=result.networks[i].bssid[4];assert(!seen[id]);seen[id]=true;
         }
         total+=result.networkCount;
         assert(bool(result.capabilities&Ath9kCapMoreBSS)==(total<cache.count));
         if(total==cache.count)break;
     }
     assert(total==(size>128?128:size));
 }
 assert(cache.evictions==1);
 q=Ath9kControlRequest();q.version=1;q.size=sizeof(q);q.channel=13;q.powerLimitTwiceDb=20;
 q.ssidLength=3;memcpy(q.ssid,"AP1",3);q.bssid[0]=2;q.flags=3;assert(validProfile(q));
 q.flags=7;assert(validProfile(q));q.flags=15;assert(validProfile(q));q.flags=9;assert(validProfile(q));q.flags=10;assert(!validProfile(q));q.flags=16;assert(!validProfile(q));q.flags=3;q.pmk[0]=1;assert(!validProfile(q));q.security=Ath9kWPA2PSK;assert(validProfile(q));
 puts("Radio discovery: raw SSID, RSN/CCMP policy, bounded IE/CSA/TIM, adjacent-channel rejection, fresh/regulatory roaming selection and cache bounds passed");
}
