#include "MacOSRXFixture.hpp"
#include "security_vectors.inc"
static bool linkUp=false;
static unsigned deliveries=0;
static Ath9kPCIDevice *nestedOwner=nullptr;
static uint8_t nestedEther[64]={};
static void onLink(void *,bool up){linkUp=up;}
static void onData(void *,const uint8_t *p,size_t n){assert(n==64&&p[12]==8);++deliveries;
 if(nestedOwner)assert(nestedOwner->networkOutput(nestedEther,sizeof(nestedEther)));}
static void finish(Ath9kPCIDevice &d,bool ack){auto *x=reinterpret_cast<T::Descriptor *>(txTestBytes);
 x->status[9]=1;x->status[1]=ack?1:2;mmio[0x0840/4]=0;nowMs+=20;assert(d.serviceStationTX(nowMs,false));}
static size_t fromAP(const uint8_t *ether,size_t n,uint8_t *raw,uint16_t seq){
 memset(raw,0,2048);raw[0]=8;raw[1]=2;memcpy(raw+4,v_sta,6);memcpy(raw+10,v_ap,6);memcpy(raw+16,ether+6,6);
 W::put16(raw+22,seq<<4);const uint8_t llc[]={0xaa,0xaa,3,0,0,0};memcpy(raw+24,llc,6);memcpy(raw+30,ether+12,n-12);return n+18;
}
static void handshake(bool hardware){
 linkUp=false;deliveries=0;
 Ath9kPCIDevice d;prepare(d);memcpy(d._macAddress,v_sta,6);
 char bssid[18],psk[65];snprintf(bssid,sizeof(bssid),"%02x:%02x:%02x:%02x:%02x:%02x",v_ap[0],v_ap[1],v_ap[2],v_ap[3],v_ap[4],v_ap[5]);
 for(unsigned i=0;i<32;++i)snprintf(psk+i*2,3,"%02x",v_pmk[i]);
 d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");d.setProperty("Ath9kStationBSSID",bssid);
 d.setProperty("Ath9kStationWPA2",true);d.setProperty("Ath9kStationPSK",psk);d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
 d.setProperty("Ath9kAR9287HardwareCCMPRX",hardware);
 const Ath9kNetworkSink sink{nullptr,onData,onLink,nullptr};d.networkSink(sink);assert(d.networkEnable(true)&&d.preparePassiveRX());
 auto *r=d._passiveRX;assert(r->security&&!d.getProperty("Ath9kStationPSK"));assert(d.startPassiveRX());
 d._iqIntegratedReport.asyncIQ.report.iqValid=d._iqIntegratedReport.iqValid=true;
 r->iqStarted=true;r->nextIQMs=nowMs+1200000;assert(d.recyclePassiveRX(false));
 r->station.phase=W::Phase::Associated;r->station.aid=7;
 auto &sec=*r->security;assert(sec.supplicant.begin(v_pmk,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));sec.begun=true;sec.deadline=nowMs+15000;
 d.stationLinkUpdate();assert(!linkUp&&!r->stationLink);
 uint8_t raw[2048];size_t length=fromAP(v_m1,sizeof(v_m1),raw,1);
 assert(d.receiveStationData(raw,length)&&r->txCount==1);assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->inFlightAuthorizes);
 assert(!r->inFlightRates.used&&reinterpret_cast<T::Descriptor *>(txTestBytes)->control[2]==((7U<<16)|0x8000U));
 // M3 can be processed before the adapter observes M2 completion. M2's ACK
 // must never authorize the port: only the queued M4 has that completion tag.
 length=fromAP(v_m3,sizeof(v_m3),raw,2);assert(d.receiveStationData(raw,length));
 assert(!sec.authorized&&sec.waitingM4ACK&&!r->txInFlight&&!linkUp);
 assert(r->nativeKeyPending==hardware);
 if(hardware){
  assert(!r->engine.hardwareDecrypt&&d.serviceStationTX(nowMs)&&!r->txInFlight);
  const auto old=r->cryptoEpoch;
  assert(d.recyclePassiveRX(false));
  assert(!r->nativeKeyPending&&r->engine.hardwareDecrypt&&r->hardwareKeys.rxProgrammed&&
         r->cryptoEpoch==old+1&&!sec.authorized&&!linkUp);
 }
 assert(d.serviceStationTX(nowMs)&&r->inFlightAuthorizes);finish(d,false);assert(!sec.authorized&&!linkUp);
 // Authentic retransmitted M3 returns cached M4 without resetting keys/PN.
 length=fromAP(v_m3,sizeof(v_m3),raw,3);assert(d.receiveStationData(raw,length));
 assert(d.serviceStationTX(nowMs));
 // EAPOL keeps its conservative one-rate series. An impossible fallback
 // completion must never authorize M4 or open the controlled port.
 auto *m4=reinterpret_cast<T::Descriptor *>(txTestBytes);
 assert(!r->inFlightRates.used&&m4->control[2]==((7U<<16)|0x8000U));
 m4->status[9]=1U|(1U<<21);m4->status[1]=1;mmio[0x0840/4]=0;
 assert(!d.serviceStationTX(nowMs,false)&&!sec.authorized&&!linkUp);
 finish(d,true);assert(sec.authorized&&linkUp&&r->stationLink);
 if(hardware){
  assert(d.beginHardwareKeyUpdate()&&d.finishHardwareKeyUpdate());
  assert(r->engine.hardwareDecrypt&&sec.authorized&&linkUp);
  d.networkEnable(false);
  assert(!linkUp&&!r->active&&!r->hardwareKeys.erasureRequired);
  d.releasePassiveRX();assert(!txTestBytes&&!dmaBytes);
  return;
 }
 uint8_t ether[64]={};memcpy(ether,v_sta,6);memcpy(ether+6,v_ap,6);ether[12]=8;
 length=fromAP(ether,sizeof(ether),raw,4);assert(!d.receiveStationData(raw,length)&&!deliveries);
 Ath9k::CCMP::State peer;peer.install(sec.supplicant.keys);uint8_t encrypted[2048];
 const size_t encryptedLength=Ath9k::CCMP::encrypt(peer,raw,length,encrypted,sizeof(encrypted));assert(encryptedLength);
 assert(d.receiveStationData(encrypted,encryptedLength)&&deliveries==1);
 assert(r->station.lastProtectedRX==nowMs);
 // A neighboring AP's multicast must never enter our MIC/replay accounting.
 uint8_t foreign[2048];memcpy(foreign,encrypted,encryptedLength);foreign[4]|=1;foreign[10]^=0x10;
 const uint64_t micBefore=sec.ccmp.micErrors,replayBefore=sec.ccmp.replayErrors;
 assert(!d.receiveStationData(foreign,encryptedLength)&&r->foreignDataDrops==1);
 assert(sec.ccmp.micErrors==micBefore&&sec.ccmp.replayErrors==replayBefore);
 assert(sec.ccmp.unicastAccepted==1&&r->wpa2Authorizations==1&&r->linkUps==1);
 nowMs+=1;assert(!d.receiveStationData(encrypted,encryptedLength)&&deliveries==1&&r->station.lastProtectedRX==nowMs-1);
 memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);
 assert(d.networkOutput(ether,sizeof(ether)));assert(r->txInFlight&&(txTestBytes[2049]&0x40U));
 assert(sec.ccmp.txPN==1);
 // A-MSDU delivery may synchronously cause a stack reply. RX plaintext
 // must remain intact while nested TX uses its own encryption workspace.
 uint8_t aggregate[2048]={0x88,2};memcpy(aggregate+4,v_sta,6);memcpy(aggregate+10,v_ap,6);memcpy(aggregate+16,v_ap,6);
 aggregate[22]=0x50;aggregate[24]=0x80;const uint8_t snap[]={0xaa,0xaa,3,0,0,0,8,0};
 for(unsigned sub=0;sub<2;++sub){const size_t at=26+sub*72;memcpy(aggregate+at,v_sta,6);memcpy(aggregate+at+6,v_ap,6);
  aggregate[at+13]=58;memcpy(aggregate+at+14,snap,8);}
 const size_t al=Ath9k::CCMP::encrypt(peer,aggregate,170,encrypted,sizeof(encrypted));assert(al==186);
 uint8_t dma[2048]={};memcpy(dma,encrypted,26);memcpy(dma+28,encrypted+26,al-26);
 memcpy(nestedEther,v_ap,6);memcpy(nestedEther+6,v_sta,6);nestedEther[12]=8;nestedOwner=&d;
 assert(d.receiveStationData(dma,al+2,true)&&deliveries==3&&sec.ccmp.txPN==3);nestedOwner=nullptr;
 // Real drain path: key-miss ciphertext without FRAME_OK still requires
 // an independent CCMP MIC, while corrupt rates never enter that exception.
 memcpy(ether,v_sta,6);memcpy(ether+6,v_ap,6);
 length=fromAP(ether,sizeof(ether),raw,8);const size_t kl=Ath9k::CCMP::encrypt(peer,raw,length,encrypted,sizeof(encrypted));
 memcpy(r->buffer(r->cursor),encrypted,kl);auto *ds=r->descriptor(r->cursor);
 ds->hw[0]=0x0b000000;ds->hw[1]=uint32_t(kl+4);ds->hw[8]=0x80000001;
 d.drainPassiveRX(1);assert(deliveries==4);
 ds=r->descriptor(r->cursor);memcpy(r->buffer(r->cursor),encrypted,kl);
 ds->hw[0]=0xa0000000;ds->hw[1]=uint32_t(kl+4);ds->hw[8]=0x80000001;
 d.drainPassiveRX(1);assert(deliveries==4);
 // A real GTK-keyed broadcast from the selected AP must be delivered,
 // whereas an invalid MIC is counted as group traffic and never delivered.
 const uint8_t keyIndex=sec.supplicant.keys.group.index;
 Ath9k::CCMP::State groupPeer;groupPeer.pairwise.install(sec.supplicant.keys.group.bytes);
 groupPeer.txPN=sec.ccmp.group[keyIndex].replay[16];
 memset(ether,0xff,6);length=fromAP(ether,sizeof(ether),raw,9);memset(raw+4,0xff,6);
 size_t groupLength=Ath9k::CCMP::encrypt(groupPeer,raw,length,encrypted,sizeof(encrypted));
 encrypted[27]|=keyIndex<<6;
 assert(d.receiveStationData(encrypted,groupLength)&&deliveries==5&&sec.ccmp.groupAccepted==1);
 groupLength=Ath9k::CCMP::encrypt(groupPeer,raw,length,encrypted,sizeof(encrypted));
 encrypted[27]|=keyIndex<<6;encrypted[groupLength-1]^=1;
 assert(!d.receiveStationData(encrypted,groupLength)&&deliveries==5&&sec.ccmp.groupMICFailures==1);
 d.networkEnable(false);assert(!sec.authorized&&!sec.ccmp.pairwise.installed&&!linkUp);
 assert((mmio[0x8048/4]&E::kSoftwareCrypto)==E::kSoftwareCrypto);
 d.stopPassiveRX("wpa2-test-complete");d.releasePassiveRX();assert(!txTestBytes&&!dmaBytes);
}
int main(){
 handshake(false);handshake(true);
 std::puts("Actual WPA2 adapter: native RX key commit after DMA stop, restore and cleanup, port held until M4 ACK, M2/M4 race, cached M3 retry, encrypted data, plaintext/replay rejection, nonce counters and key wiping passed");
}
