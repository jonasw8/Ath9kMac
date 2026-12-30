#pragma once
#include "StationAdapterFixture.hpp"
#include <vector>
namespace H=Ath9k::HT20;
[[maybe_unused]] static void authorize(Ath9kPCIDevice &d){auto *r=d._passiveRX;auto &s=*r->security;
 using S=AthSecurity::Supplicant<Ath9kKernelCrypto>;
 assert(s.supplicant.begin(v_pmk,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));
 assert(s.supplicant.receive(v_m1,sizeof(v_m1))==S::Reply&&s.supplicant.receive(v_m3,sizeof(v_m3))==S::Keys);
 s.ccmp.install(s.supplicant.keys);s.authorized=s.begun=true;s.deadline=nowMs+15000;d.stationLinkUpdate();
 r->station.htActive=true;r->station.htPeer.ht=r->station.htPeer.wmm=r->station.htPeer.operation=true;
 r->station.htPeer.rxMCS=0xffff;r->station.htPeer.maximumAggregate=16383;r->station.htPeer.shortGI=true;
 r->station.htPeer.density=7;
}
[[maybe_unused]] static void finishSingle(Ath9kPCIDevice &d){auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
 ds->status[9]=1;ds->status[1]=1;mmio[0x0840/4]=mmio[0x0a00/4]=0;++nowMs;assert(d.serviceStationTX(nowMs,false));}
[[maybe_unused]] static void management(R *r,uint8_t *p){memset(p,0,64);p[0]=0xd0;memcpy(p+4,v_sta,6);memcpy(p+10,v_ap,6);memcpy(p+16,v_ap,6);(void)r;}
[[maybe_unused]] static std::vector<uint8_t> wire(R *r,unsigned slot){const auto *base=deviceTXBytes()+slot*R::txSlotStride;
 const auto *ds=reinterpret_cast<const T::Descriptor *>(base);const unsigned length=(ds->control[0]&4095U)-4;
 assert(length==r->txSlots[slot].length&&(ds->control[1]&4095U)==length+2);
 assert(base[2048+26]==0&&base[2048+27]==0);std::vector<uint8_t> out(length);
 memcpy(out.data(),base+2048,26);memcpy(out.data()+26,base+2048+28,length-26);return out;
}
[[maybe_unused]] static void finishAggregate(Ath9kPCIDevice &d,uint16_t start,uint64_t bitmap,bool ba=true){auto *r=d._passiveRX;
 auto *last=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(r->txBatchCount-1)*R::txSlotStride);
 last->status[0]=ba?0x40000000U:0;last->status[1]=1;last->status[3]=uint32_t(bitmap);last->status[4]=uint32_t(bitmap>>32);
 last->status[9]=1U|(uint32_t(start)<<1);mmio[0x0840/4]=mmio[0x0a00/4]=0;++nowMs;assert(d.serviceStationTX(nowMs,false));}
