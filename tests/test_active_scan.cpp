#include "../Ath9kMac/Hardware/80211/ActiveScan.hpp"
#include "../Ath9kMac/Hardware/80211/RadioDiscovery.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
int main(){
 Ath9k::ActiveScan::State scan;uint8_t out[128],mac[6]={2,1,2,3,4,5};scan.requested=true;
 assert(!scan.probe(out,sizeof(out),mac,1,100,false)&&scan.deferred==1&&!scan.sent);
 scan.length=6;memcpy(scan.ssid,"hidden",6);
 assert(scan.probe(out,sizeof(out),mac,1,100,true)==51&&out[0]==0x40&&out[4]==0xff&&out[16]==0xff);
 assert(!memcmp(out+10,mac,6)&&out[24]==0&&out[25]==6&&!memcmp(out+26,"hidden",6));
 assert(!scan.probe(out,sizeof(out),mac,1,199,true));
 assert(scan.probe(out,sizeof(out),mac,1,200,true)&&scan.probe(out,sizeof(out),mac,1,300,true));
 assert(!scan.probe(out,sizeof(out),mac,1,400,true)&&scan.sent==3);
 scan.channel();assert(scan.probe(out,sizeof(out),mac,13,400,true)&&scan.sent==4);
 assert(!scan.probe(out,20,mac,13,500,true));
 uint8_t response[64]={0x50};memcpy(response+10,mac,6);memcpy(response+16,mac,6);response[34]=1;
 const uint8_t ies[]={0,6,'h','i','d','d','e','n',3,1,13};memcpy(response+36,ies,sizeof(ies));
 Ath9k::RadioDiscovery::Announcement b;
 assert(Ath9k::RadioDiscovery::parse(response,36+sizeof(ies),13,-45,100,b)&&b.bss.ssidLength==6);
 Ath9k::RadioDiscovery::Cache cache;cache.observe(b.bss);auto hidden=b.bss;hidden.ssidLength=0;hidden.flags|=2;
 hidden.seenMs=200;cache.observe(hidden);assert(cache.entries[0].ssidLength==6&&!(cache.entries[0].flags&2U));
 hidden.seenMs=30101;cache.observe(hidden);assert(!cache.entries[0].ssidLength);
 cache.observe(b.bss);hidden=b.bss;hidden.channel=12;hidden.ssidLength=0;hidden.seenMs=200;
 cache.observe(hidden);assert(!cache.entries[0].ssidLength);
 response[10]^=1;assert(!Ath9k::RadioDiscovery::parse(response,36+sizeof(ies),13,-45,100,b));
 response[10]^=1;response[0]|=1;assert(!Ath9k::RadioDiscovery::parse(response,36+sizeof(ies),13,-45,100,b));
 puts("Active scan: raw directed/wildcard SSID, bounded probe cadence, explicit authorization and Probe Response cache validation passed");
}
