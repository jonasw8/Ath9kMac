#include "HTAdapterFixture.hpp"
int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);r->blockAck.tx.active=true;
  assert(d.serviceStationTX(nowMs));uint8_t action[64];management(r,action);action[24]=7;action[25]=1;action[26]=1;
  assert(d.receiveHTManagement(action,27)&&r->station.htPeer.smps==0&&r->station.htPeer.rxMCS==255&&!r->htRuntimeConfigured);
  assert(d.serviceStationTX(nowMs)&&r->htRateControl.supported==255);
  action[26]=3;assert(d.receiveHTManagement(action,27)&&r->station.htPeer.smps==1&&r->station.htPeer.rxMCS==65535);
  assert(d.serviceStationTX(nowMs));r->htRateControl.stats[15].successes=8;r->htRateControl.stats[15].probability=1024;
  uint8_t ether[512]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
  assert(d.networkOutput(ether,sizeof(ether))&&r->txInFlight&&(r->txSlots[0].image.control[0]&0x00400000U));
  const auto pn=r->security->ccmp.txPN;action[26]=1;
  assert(d.receiveHTManagement(action,27)&&!r->txInFlight&&r->txStopVerified&&r->active&&r->stationLink&&!r->txBlocked);
  assert(r->security->ccmp.txPN==pn);action[26]=2;assert(!d.receiveHTManagement(action,27));
  action[26]=0;assert(d.receiveHTManagement(action,27)&&r->station.htPeer.smps==3);
  d.stopPassiveRX("smps-end");d.releasePassiveRX();
 }
 puts("SMPS runtime: AP action validation, 1SS/2SS table transitions, RTS for dynamic 2SS and verified stop before restriction without PN reset passed");
}
