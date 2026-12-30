#include "StationAdapterFixture.hpp"
static R *tracked=nullptr;static uint8_t frame[2048];static size_t length=0;
static void completeFirst(){packet(tracked,0,frame,length);}
static bool reject(void *,const uint8_t *,size_t){return false;}
static unsigned flushes=0;static void flush(void *){++flushes;}
int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,false,indirect);tracked=r;uint8_t ether[64]={};
  memcpy(ether,v_sta,6);memcpy(ether+6,v_ap,6);ether[12]=8;length=fromAP(ether,sizeof(ether),frame);
  // The old reader copied zero metadata, then saw the producer's new DONE.
  // A DONE-first consumer must leave the not-yet-owned descriptor untouched.
  midDescriptorRead=completeFirst;d.drainPassiveRX(1);
  assert(!delivered&&!r->consumed&&!r->lengthErrors&&midDescriptorRead);
  midDescriptorRead=nullptr;completeFirst();d.drainPassiveRX(1);
  assert(delivered==1&&r->consumed==1&&!r->lengthErrors);
  // Drop the complete 3-descriptor DMA chain, including its terminal tail,
  // although each continuation deliberately resembles a valid Ethernet MPDU.
  for(unsigned i=1;i<4;++i)packet(r,i,frame,length,i<3);
  d.drainPassiveRX(3);assert(delivered==1&&r->consumed==4&&r->rxSequenceDrops==3&&!r->rxDiscardUntilEnd);
  packet(r,4,frame,length);d.drainPassiveRX(1);assert(delivered==2);
  // Rejected frontend storage must not count as accepted Ethernet RX.
  d.networkSink({nullptr,nullptr,nullptr,nullptr,reject,flush,nullptr});
  const auto accepted=r->ethernetRX;packet(r,5,frame,length);d.drainPassiveRX(1);
  assert(r->ethernetRX==accepted&&flushes);
  d.stopPassiveRX("transactions-done");d.releasePassiveRX();
 }
 Ath9kPCIDevice failed;prepare(failed);failed._integratedRunning=failed._integratedAsyncPending=false;
 mmio[0x981c/4]=0;mmio[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
 uint32_t before[16384];memcpy(before,mmio,sizeof(mmio));failHeapBytes=sizeof(INIPreparationWorkspace);
 failed.runIntegratedINI(Ath9k::decodeSREV(0x1802ff));
 assert(!failed._integratedAttempted&&!failed._integratedRunning&&!memcmp(before,mmio,sizeof(mmio)));
 assert(static_cast<OSString *>(failed.getProperty("Ath9kIntegratedINIStatus"))->isEqualTo("workspace-allocation-failed"));
 failHeapBytes=0;
 std::puts("RX transactions: DONE-first ownership, late producer completion, coherent/indirect backing, entire MORE-chain rejection and frontend rejection/flush passed");
}
