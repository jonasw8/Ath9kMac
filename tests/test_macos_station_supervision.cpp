#include "HTAdapterFixture.hpp"
static void probeWithBacklog(bool indirect,bool ht) {
 Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);
 r->station.htActive=r->station.wmmActive=ht;
 r->blockAck.tx.active=ht;r->blockAck.tx.window=16;
 r->station.rateCount=2;r->station.rates[0]=0x82;r->station.rates[1]=0x84;
 r->station.lastBeaconFrame=nowMs;
 uint8_t ethernet[180]={};memcpy(ethernet,v_ap,6);memcpy(ethernet+6,v_sta,6);ethernet[12]=8;
 r->txServicing=true;
 for(unsigned i=0;i<4;++i)assert(d.networkOutput(ethernet,sizeof(ethernet)));
 r->txServicing=false;
 nowMs+=6000;
 assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->stationLink&&r->txCount==4);
 assert(r->txBatchCount==1&&!r->txAggregate&&r->txSlots[0].apProbe&&deviceTXBytes()[2048]==0x40);
 assert(r->station.probeRequests==1&&r->station.probeACKed==0&&r->station.probeDeadline==nowMs+250);
 finishSingle(d);
 assert(r->station.probeACKed==1&&r->station.probeResponses==0);

 uint8_t response[128]={0x50};memcpy(response+4,v_sta,6);memcpy(response+10,v_ap,6);memcpy(response+16,v_ap,6);
 W::put16(response+32,100);W::put16(response+34,0x11);
 const uint8_t ies[]={0,3,'A','P','1',1,2,0x82,0x84,3,1,1};
 memcpy(response+36,ies,sizeof(ies));memcpy(response+36+sizeof(ies),v_rsn,sizeof(v_rsn));
 nowMs+=20;
 assert(r->station.managementFrame(response,36+sizeof(ies)+sizeof(v_rsn),nowMs));
 assert(r->stationLink&&r->station.probeResponses==1&&r->station.lastProbeResponse==nowMs);
 nowMs+=2000;r->station.protectedPeerRX(nowMs);
 nowMs+=10001;
 assert(d.serviceStationTX(nowMs)&&!r->stationLink);
 auto *snapshot=OSDynamicCast(OSDictionary,d.getProperty("Ath9kLastPeerActivityTimeout"));
 assert(snapshot);
 const auto field=[&](const char *name){
     auto *value=static_cast<const OSNumber *>(dictionaries.at(snapshot).at(name));
     return numbers.at(value);
 };
 assert(field("BeaconAgeMs")==18022&&field("ProtectedRXAgeMs")==10001&&field("ProbeResponseAgeMs")==12001);
 assert(field("ProbesSubmitted")==1&&field("ProbesACKed")==1&&field("ProbeResponses")==1&&field("TXQueued")==4);
 d.stopPassiveRX("probe-with-backlog-end");d.releasePassiveRX();
}

int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);
  r->blockAck.tx.active=true;
  nowMs+=30001;r->station.lastBeacon=nowMs;
  const auto pn=r->security->ccmp.txPN;
  assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->txBatchCount==1&&!r->txAggregate);
  assert(r->txSlots[0].keepalive&&r->txSlots[0].management&&!r->txSlots[0].authorizes);
  assert(deviceTXBytes()[2048]==0x48&&deviceTXBytes()[2049]==1&&r->keepaliveSent==1);
  assert(r->txSlots[0].length==24&&r->security->ccmp.txPN==pn);
  finishSingle(d);assert(r->keepaliveACKed==1&&r->stationLink&&r->security->ccmp.txPN==pn);
  assert(d.serviceStationTX(nowMs)&&!r->txInFlight);
  nowMs+=6000;assert(d.serviceStationTX(nowMs)&&r->txInFlight);
  assert(deviceTXBytes()[2048]==0x40&&!r->txSlots[0].keepalive&&r->station.probeRequests==1);
  finishSingle(d);
  // No new liveness traffic when the port is closed for pairwise rekey.
  r->security->waitingM4ACK=true;r->security->authorized=false;d.stationLinkUpdate();
  assert(!r->stationLink&&!r->nextKeepaliveMs);
  d.stopPassiveRX("supervision-end");d.releasePassiveRX();
  probeWithBacklog(indirect,false);
  probeWithBacklog(indirect,true);
 }
 puts("Station supervision: idle keepalive, directed probes before legacy/HT20 backlog, separate ACK and response, and pre-teardown loss snapshot passed");
}
