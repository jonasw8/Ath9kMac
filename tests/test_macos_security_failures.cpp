#include "StationAdapterFixture.hpp"
static void authorized(Ath9kPCIDevice &d){
 auto *r=d._passiveRX;auto &sec=*r->security;using S=AthSecurity::Supplicant<Ath9kKernelCrypto>;
 assert(sec.supplicant.begin(v_pmk,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));
 assert(sec.supplicant.receive(v_m1,sizeof(v_m1))==S::Reply);
 assert(sec.supplicant.receive(v_m3,sizeof(v_m3))==S::Keys);
 sec.ccmp.install(sec.supplicant.keys);sec.begun=sec.authorized=true;sec.deadline=nowMs+15000;
 d.stationLinkUpdate();assert(r->stationLink);
}
static void dispose(Ath9kPCIDevice &d){
 auto *r=d._passiveRX;stuckTX=false;mmio[0x0a00/4]=mmio[0x0840/4]=0;
 // Only the test fixture models this independent physical power-cycle proof.
 r->retainedForSafety=false;r->engine.failure=false;d._recoveryUncertain=false;
 d.stopPassiveRX("negative-security-test-end");d.releasePassiveRX();
}
int main(){
 for(unsigned fault=0;fault<4;++fault){
  Ath9kPCIDevice d;auto *r=ready(d,true);authorized(d);auto &sec=*r->security;
  const uint8_t *key=fault==1?r_pair1:fault>=2?v_m3:r_group_new;
  const size_t size=fault==1?sizeof(r_pair1):fault>=2?sizeof(v_m3):sizeof(r_group_new);
  if(fault==2){sec.reset();using S=AthSecurity::Supplicant<Ath9kKernelCrypto>;
   assert(sec.supplicant.begin(v_pmk,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));
   assert(sec.supplicant.receive(v_m1,sizeof(v_m1))==S::Reply);sec.begun=true;}
  if(fault<3){mmio[0x0a00/4]=1;stuckTX=true;resetClearsDMA=false;}
  else{r->txCount=R::txCapacity;mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;} // authenticated GTK response cannot be queued
  uint8_t raw[2048];const auto n=fromAP(key,size,raw);packet(r,0,raw,n);d.drainPassiveRX(1);
  assert(!r->active&&!r->stationLink&&!sec.authorized&&r->runtimeRecoveryRequests==1);
  assert(d.getProperty("Ath9kStationLastSecurityFailure"));
  if(fault<3)assert(r->retainedForSafety&&d._recoveryUncertain);
  else assert(r->dmaResetProofVerified&&d._resetReinitPending);
  assert(!sec.ccmp.pairwise.installed);dispose(d);
 }
 // With a verified TX stop, a normal GTK install and reply stays operational.
 Ath9kPCIDevice d;auto *r=ready(d,true);authorized(d);
 assert(d.processEAPOL(r_group_new,sizeof(r_group_new))&&r->active&&r->security->ccmp.group[2].installed);
 assert(!r->runtimeRecoveryRequests);dispose(d);
 std::puts("WPA2 operational failures: pairwise/M3/GTK stop and reply-queue faults close port, invoke PCI recovery/quarantine, wipe keys; clean GTK succeeds");
}
