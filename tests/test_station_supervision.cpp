#include "../Ath9kMac/Hardware/80211/Station.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
namespace W=Ath9k::Station;
int main(){
 W::Config c;c.enabled=true;c.ssidLength=3;memcpy(c.ssid,"AP1",3);
 const uint8_t mac[]={2,1,2,3,4,5},ap[]={2,6,7,8,9,10};memcpy(c.mac,mac,6);memcpy(c.bssid,ap,6);
 W::State s;assert(s.configure(c));s.phase=W::Phase::Associated;s.lastBeacon=1000;
 s.rateCount=2;s.rates[0]=0x82;s.rates[1]=0x84;
 uint8_t request[128]={};s.tick(6001);assert(s.pendingProbe&&s.phase==W::Phase::Associated);
 auto n=s.nextManagement(request,sizeof(request),6001);
 assert(n==33&&W::le16(request)==0x40&&W::equal(request+4,ap,6)&&W::equal(request+10,mac,6));
 assert(request[24]==0&&request[25]==3&&!memcmp(request+26,"AP1",3)&&s.probeRequests==1);
 s.tick(6200);assert(!s.pendingProbe);s.tick(6251);assert(s.pendingProbe);
 assert(s.nextManagement(request,sizeof(request),6251)&&s.probeAttempts==2);
 uint8_t response[96]={0x50};memcpy(response+4,mac,6);memcpy(response+10,ap,6);memcpy(response+16,ap,6);
 W::put16(response+32,100);W::put16(response+34,1);
 const uint8_t ie[]={0,3,'A','P','1',1,2,0x82,0x84,3,1,1};memcpy(response+36,ie,sizeof(ie));
 const auto length=36+sizeof(ie);
 response[length-1]=6;assert(!s.managementFrame(response,length,6300)&&s.lastBeacon==1000);
 response[length-1]=1;assert(s.managementFrame(response,length,6300)&&s.lastBeacon==6300&&s.probeResponses==1&&!s.pendingProbe&&!s.probeAttempts);
 uint8_t duplicate[128];memcpy(duplicate,response,length);memcpy(duplicate+length,ie,5);
 assert(!s.managementFrame(duplicate,length+5,6400)&&s.lastBeacon==6300);
 response[1]=0x40;assert(!s.managementFrame(response,length,6400));response[1]=0;
 // Pairwise protected traffic keeps an otherwise healthy link up during
 // beacon loss. The TIM/DTIM clock still refers to the last real beacon.
 s.protectedPeerRX(16299);s.tick(16301);
 assert(s.phase==W::Phase::Associated&&!s.pendingProbe&&s.lastBeacon==6300&&s.lastProtectedRX==16299);
 // Permanent loss keeps the same bounded deadline after both go silent.
 s.tick(26300);assert(s.phase==W::Phase::Backoff&&!s.pendingProbe&&!s.lastProtectedRX);
 s.enable();assert(!s.pendingProbe);s.disable();assert(!s.nextManagement(request,sizeof(request),17000));
 puts("Station supervision: directed AP probing, bounded retries, strict response/IE validation, liveness refresh and hard loss deadline passed");
}
