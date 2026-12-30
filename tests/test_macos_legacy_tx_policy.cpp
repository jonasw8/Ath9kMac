#include "StationAdapterFixture.hpp"
namespace P=Ath9k::LegacyTXPolicy;
static void complete(Ath9kPCIDevice &d){
 auto *ds=reinterpret_cast<T::Descriptor *>(txTestBytes);ds->status[1]=1;ds->status[9]=1;
 mmio[0x0840/4]=mmio[0x0a00/4]=0;++nowMs;assert(d.serviceStationTX(nowMs,false));
}
int main(){
 Ath9kPCIDevice d;auto *r=ready(d);r->station.capability=0x421;r->station.erpProtection=true;
 const uint8_t rates[]={0x82,0x84,0x8b,0x96,0x8c,18,0x98,36,0xb0,72,96,108};
 memcpy(r->station.rates,rates,12);r->station.rateCount=12;
 assert(r->rateControl.configure(rates,12,0x1b,true));r->rateControl.stats[11].successes=2;
 uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
 assert(d.networkOutput(ether,sizeof(ether))&&r->txInFlight);
 auto *ds=reinterpret_cast<T::Descriptor *>(txTestBytes);assert((ds->control[3]&255U)==0x0c);
 assert((ds->control[0]&0x80400000U)==0x80000000U&&(ds->control[2]&0x8000U));
 assert(W::le16(txTestBytes+2050)==44&&(ds->control[4]&0x8000U));
 assert((ds->control[4]&0x7fffU)==P::duration(0x0c,1536,true));
 const auto plan=r->inFlightRates;
 for(unsigned j=0;j<plan.used;++j){const uint32_t word=ds->control[4+j/2]>>(16U*(j%2));
  assert(bool(word&0x8000U)==!P::cck(plan.series[j].rate));
  assert((word&0x7fffU)==P::duration(plan.series[j].rate,1536,true));}
 complete(d);r->station.erpProtection=false;
 assert(d.networkOutput(ether,sizeof(ether)));ds=reinterpret_cast<T::Descriptor *>(txTestBytes);
 assert(!(ds->control[0]&0x80400000U)&&!(ds->control[4]&0x80008000U));complete(d);
 r->txRTSThreshold=0;assert(d.networkOutput(ether,sizeof(ether)));ds=reinterpret_cast<T::Descriptor *>(txTestBytes);
 assert((ds->control[0]&0x80400000U)==0x00400000U&&(ds->control[4]&0x80008000U));complete(d);
 const uint8_t cck[]={0x82,0x84,0x8b,0x96};memcpy(r->station.rates,cck,4);r->station.rateCount=4;
 assert(r->rateControl.configure(cck,4,0x1b,true));r->rateControl.stats[5].successes=2;r->txRTSThreshold=2347;
 assert(d.networkOutput(ether,64));ds=reinterpret_cast<T::Descriptor *>(txTestBytes);
 assert((ds->control[3]&255U)==0x1c&&W::le16(txTestBytes+2050)==116);complete(d);
 assert(r->txRateTraffic[0][11].attempts>=3&&r->txRateTraffic[0][5].successes==1);
 d.publishPassiveRX();assert(properties.count("Ath9kTXDataRate54000Attempts"));
 d.stopPassiveRX("tx-policy-done");d.releasePassiveRX();
 std::puts("Actual TX adapter: primary/fallback duration, ACK NAV, dynamic ERP CTS protection, forced RTS, short CCK hardware rate and per-class/rate telemetry passed");
}
