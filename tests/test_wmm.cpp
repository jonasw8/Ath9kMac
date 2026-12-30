#include "../Ath9kMac/Hardware/80211/Station.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
int main(){
 namespace W=Ath9k::WMM;uint8_t ether[96]={};ether[12]=8;ether[14]=0x45;
 for(unsigned dscp=0;dscp<64;++dscp)for(unsigned ecn=0;ecn<4;++ecn){ether[15]=uint8_t(dscp*4+ecn);
  const unsigned expected=(dscp==46||dscp==44)?6:dscp==1?1:dscp/8;
  assert(W::classify(ether,sizeof(ether))==expected);}
 ether[12]=0x86;ether[13]=0xdd;
 for(unsigned dscp=0;dscp<64;++dscp){ether[14]=uint8_t(0x60|(dscp>>2));ether[15]=uint8_t(dscp<<6);
  assert(W::classify(ether,sizeof(ether))==((dscp==46||dscp==44)?6:dscp==1?1:dscp/8));}
 ether[12]=0x81;ether[13]=0;for(unsigned pcp=0;pcp<8;++pcp){ether[14]=uint8_t(pcp<<5);assert(W::classify(ether,sizeof(ether))==pcp);}
 assert(!W::classify(nullptr,0)&&!W::classify(ether,13));
 W::Parameters ac[4];ac[3].admission=true;assert(W::permittedTID(6,ac)==5);
 ac[2].admission=true;assert(W::permittedTID(6,ac)==3);
 ac[0].admission=true;assert(W::permittedTID(6,ac)==2);ac[1].admission=true;assert(W::permittedTID(6,ac)==16);
 for(unsigned mask=0;mask<16;++mask){
  for(unsigned i=0;i<4;++i)ac[i].admission=bool(mask&(1U<<i));
  for(unsigned up=0;up<8;++up){
   const unsigned next[]={2,16,16,2,3,3,5,5};
   unsigned expected=up;
   while(expected<8&&ac[W::category(expected)].admission)expected=next[expected];
   assert(W::permittedTID(up,ac)==expected);
  }
 }
 W::Scheduler scheduler;unsigned counts[4]={};for(unsigned i=0;i<900;++i)++counts[scheduler.choose(15)];
 assert(counts[0]==400&&counts[1]==100&&counts[2]==200&&counts[3]==200);
 assert(scheduler.choose(0)==4&&scheduler.choose(2)==1);
 const uint8_t parameters[]={0,0x50,0xf2,2,1,1,3,0,3,0xa4,0,0,0x27,0xa4,0,0,0x42,0x43,94,0,0x62,0x32,47,0};
 Ath9k::HT20::Peer peer;assert(peer.parameters(parameters,sizeof(parameters))&&peer.wmm);
 assert(peer.ac[0].cwMin==15&&peer.ac[1].aifs==7&&peer.ac[2].txop==94&&peer.ac[3].cwMin==3&&peer.ac[3].cwMax==7);
 // WMM is independent of HT. A legacy-only association must advertise
 // WMM Information, accept all four EDCA records and send QoS Data.
 namespace S=Ath9k::Station;S::State station;S::Config cfg;cfg.enabled=true;cfg.htEnabled=false;
 cfg.mac[0]=2;cfg.bssid[0]=4;cfg.ssid[0]='A';cfg.ssidLength=1;assert(station.configure(cfg));
 uint8_t b[128]={0x80};std::memcpy(b+10,cfg.bssid,6);std::memcpy(b+16,cfg.bssid,6);b[32]=100;b[34]=1;
 const uint8_t ies[]={0,1,'A',1,1,0x82,3,1,1};std::memcpy(b+36,ies,sizeof(ies));
 unsigned end=36+sizeof(ies);b[end++]=221;b[end++]=24;std::memcpy(b+end,parameters,sizeof(parameters));end+=sizeof(parameters);
 assert(station.beacon(b,end,1)&&station.wmmRequested&&!station.htRequested);
 station.pendingAuth=false;station.pendingAssoc=true;station.phase=S::Phase::Associating;
 uint8_t outgoing[256];const auto assoc=station.nextManagement(outgoing,sizeof(outgoing),2);
 bool wmm=false,ht=false;for(size_t at=28;at<assoc;at+=2+outgoing[at+1]){wmm|=outgoing[at]==221;ht|=outgoing[at]==45;}
 assert(wmm&&!ht);
 uint8_t response[96]={0x10};std::memcpy(response+4,cfg.mac,6);std::memcpy(response+10,cfg.bssid,6);std::memcpy(response+16,cfg.bssid,6);
 response[28]=7;response[30]=221;response[31]=24;std::memcpy(response+32,parameters,sizeof(parameters));
 assert(station.managementFrame(response,56,3)&&station.wmmActive&&!station.htActive);
 std::memset(ether,0,sizeof(ether));std::memcpy(ether+6,cfg.mac,6);ether[12]=8;ether[14]=0x45;ether[15]=uint8_t(46U<<2);
 assert(station.encapsulate(ether,sizeof(ether),outgoing,sizeof(outgoing))==sizeof(ether)+20&&outgoing[0]==0x88&&outgoing[24]==6);
 auto admission=peer;uint8_t beAdmission[24];std::memcpy(beAdmission,parameters,24);beAdmission[8]|=16;
 admission=Ath9k::HT20::Peer();assert(admission.parameters(beAdmission,24)&&admission.ac[0].admission);
 puts("WMM: IPv4/IPv6 DSCP and VLAN PCP mapping, ACM downgrade, weighted starvation bound and all four EDCA records passed");
}
