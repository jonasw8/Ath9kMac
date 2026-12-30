#pragma once

#include "MacOSRXFixture.hpp"
#include "security_vectors.inc"
#include "rekey_vectors.inc"
static unsigned delivered=0;
static void onData(void *,const uint8_t *,size_t){++delivered;}
[[maybe_unused]] static R *ready(Ath9kPCIDevice &d,bool secure=false,bool indirect=false,unsigned completionPollMs=1){
 prepare(d);bounceRX=bounceTX=indirect;memcpy(d._macAddress,v_sta,6);
 char bssid[18],psk[65];snprintf(bssid,sizeof(bssid),"%02x:%02x:%02x:%02x:%02x:%02x",v_ap[0],v_ap[1],v_ap[2],v_ap[3],v_ap[4],v_ap[5]);
 for(unsigned i=0;i<32;++i)snprintf(psk+i*2,3,"%02x",v_pmk[i]);
 d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");d.setProperty("Ath9kStationBSSID",bssid);
 d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);d.setProperty("Ath9kStationWPA2",secure);
 d.setProperty("Ath9kTXCompletionPollMs",UInt64(completionPollMs),32);
 if(secure)d.setProperty("Ath9kStationPSK",psk);
 d.networkSink({nullptr,onData,nullptr,nullptr});assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());
 auto *r=d._passiveRX;emulateNF=true;d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
 r->iqStarted=true;r->nextIQMs=nowMs+1200000;d.servicePassiveRX(false);
 assert(r->active&&r->streaming&&r->stationConfigured);
 // This shortcut bypasses beacon selection. Pin the cipher of v_rsn as a real join does.
 if(secure)r->station.groupCipher=AthSecurity::GroupCipher::CCMP;
 r->station.phase=W::Phase::Associated;r->station.aid=7;r->station.lastBeacon=nowMs;
 d.stationLinkUpdate();delivered=0;return r;
}
[[maybe_unused]] static size_t fromAP(const uint8_t *ether,size_t n,uint8_t *raw){
 memset(raw,0,2048);raw[0]=8;raw[1]=2;memcpy(raw+4,v_sta,6);memcpy(raw+10,v_ap,6);memcpy(raw+16,v_ap,6);
 const uint8_t snap[]={0xaa,0xaa,3,0,0,0};memcpy(raw+24,snap,6);memcpy(raw+30,ether+12,n-12);return n+18;
}
[[maybe_unused]] static void packet(R *,unsigned i,const uint8_t *p,size_t n,bool more=false){
 memcpy(deviceRXBytes()+R::descriptorBytes+i*R::bufferStride,p,n);auto *ds=reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+i*R::stride);ds->hw[0]=0x0c000000;ds->hw[1]=uint32_t(n+4)|(more?0x1000U:0);ds->hw[8]=3;
}

