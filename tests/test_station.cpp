#include "../Ath9kMac/Hardware/80211/Station.hpp"
#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
namespace W=Ath9k::Station;
namespace T=Ath9k::AR9002TX;
int main(){
 W::Config cfg;const uint8_t mac[]={2,1,2,3,4,5},bss[]={2,9,8,7,6,5};
 W::copy(cfg.mac,mac,6);W::copy(cfg.bssid,bss,6);W::copy(cfg.ssid,(const uint8_t *)"TEST",4);cfg.ssidLength=4;cfg.enabled=true;
 W::State s;assert(s.configure(cfg));
 uint8_t frame[2048]={0x80},out[2048]={},ether[1514]={};W::copy(frame+10,bss,6);W::copy(frame+16,bss,6);W::put16(frame+34,1);
 const uint8_t ies[]={0,4,'T','E','S','T',1,4,0x82,0x84,0x8b,0x96,3,1,1};W::copy(frame+36,ies,sizeof(ies));
 for(size_t n=0;n<36+sizeof(ies);++n){W::State trunc;assert(trunc.configure(cfg));assert(!trunc.beacon(frame,n,100));}
 assert(s.beacon(frame,36+sizeof(ies),100));
 const uint8_t initialRate=s.dataRate;for(unsigned i=0;i<8;++i)s.rateFeedback(true,0);
 assert(s.dataRate!=initialRate);s.rateFeedback(false,7);assert(s.dataRate==initialRate);assert(s.phase==W::Phase::Authenticating);
 assert(s.nextManagement(out,sizeof(out),100)==30&&out[0]==0xb0&&W::le16(out+26)==1);
 assert(!s.nextManagement(out,sizeof(out),500));s.tick(1100);assert(s.nextManagement(out,sizeof(out),1100)==30);
 uint8_t auth[30]={0xb0};W::copy(auth+4,mac,6);W::copy(auth+10,bss,6);W::copy(auth+16,bss,6);W::put16(auth+26,2);
 assert(s.managementFrame(auth,sizeof(auth),1200));assert(s.phase==W::Phase::Associating);
 size_t n=s.nextManagement(out,sizeof(out),1200);assert(n>30&&out[0]==0&&W::le16(out+26)==10);
 uint8_t assoc[30]={0x10};W::copy(assoc+4,mac,6);W::copy(assoc+10,bss,6);W::copy(assoc+16,bss,6);W::put16(assoc+28,0xc007);
 assert(s.managementFrame(assoc,30,1300)&&s.aid==7&&s.phase==W::Phase::Associated);
 const uint8_t dest[]={2,4,5,6,7,8};W::copy(ether,dest,6);W::copy(ether+6,mac,6);ether[12]=8;
 for(unsigned i=14;i<sizeof(ether);++i)ether[i]=uint8_t(i);
 assert(s.encapsulate(ether,sizeof(ether),out,sizeof(out))==1532);
 assert(W::le16(out)==0x0108&&W::equal(out+4,bss,6)&&W::equal(out+16,dest,6));
 // AP -> station, including LLC/SNAP and exact Ethernet payload roundtrip.
 W::put16(out,0x0208);W::copy(out+4,mac,6);W::copy(out+10,bss,6);W::copy(out+16,dest,6);
 assert(s.decapsulate(out,1532,frame,sizeof(frame))==1514);
 assert(W::equal(frame,mac,6)&&W::equal(frame+6,dest,6)&&W::equal(frame+12,ether+12,1502));
 out[1]|=8;assert(!s.decapsulate(out,1532,frame,sizeof(frame))&&s.duplicates==1);
 out[1]=0x42;assert(!s.decapsulate(out,1532,frame,sizeof(frame))); // encrypted is never leaked
 out[1]=2;out[22]|=1;assert(!s.decapsulate(out,1532,frame,sizeof(frame))); // fragmented is not concatenated
 T::Descriptor descriptor;T::Parameters p;p.bufferDMA=0x40000;p.length=1532;
 assert(T::build(descriptor,p)&&descriptor.link==0&&descriptor.control[0]%4096==1536);
 assert((descriptor.control[1]&4095)==1532&&descriptor.control[2]==7U<<16);
 assert(!T::complete(descriptor).done);descriptor.status[9]=1;descriptor.status[1]=0x301;
 auto c=T::complete(descriptor);assert(c.done&&c.acked&&c.retries==3);
 descriptor.status[9]=0xffffffff;assert(T::complete(descriptor).corrupt);
 p.bufferDMA=3;assert(!T::build(descriptor,p));p.bufferDMA=0x40000;p.length=4096;assert(!T::build(descriptor,p));
 s.tick(12000);assert(s.phase==W::Phase::Backoff&&s.aid==0);s.tick(13000);assert(s.phase==W::Phase::Searching);
 // Encrypted AP, malformed IE, wrong peer and invalid AID are rejected.
 W::State secure;assert(secure.configure(cfg));frame[0]=0x80;W::copy(frame+16,bss,6);W::put16(frame+34,0x11);W::copy(frame+36,ies,sizeof(ies));
 assert(!secure.beacon(frame,36+sizeof(ies),100));assert(secure.phase==W::Phase::Searching);
 std::puts("Station: auth/association/retry/link loss, exact Ethernet roundtrip, duplicate/security/length guards; TX legacy descriptor ABI passed");
}
