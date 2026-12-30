#include "../Ath9kMac/Hardware/80211/RXReorder.hpp"
#include "../Ath9kMac/Hardware/80211/CCMP.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
namespace R=Ath9k::RXReorder;namespace H=Ath9k::HT20;
static std::vector<unsigned> order;
static void record(void *,const uint8_t *p,size_t){order.push_back(H::le16(p+22)>>4);}
static void frame(uint8_t *p,unsigned sequence){p[0]=0x88;p[1]=2;p[4]=2;p[10]=4;H::put16(p+22,uint16_t(sequence<<4));}
int main(){
 auto r=std::make_unique<R::State>();uint8_t p[64]={};assert(r->start(0,4094,16));
 frame(p,4095);assert(r->accept(0,p,sizeof(p),1,nullptr,record)&&order.empty());
 frame(p,0);assert(r->accept(0,p,sizeof(p),2,nullptr,record)&&order.empty());
 frame(p,4094);assert(r->accept(0,p,sizeof(p),3,nullptr,record));assert((order==std::vector<unsigned>{4094,4095,0}));
 assert(r->accept(0,p,sizeof(p),4,nullptr,record)&&r->old==1&&order.size()==3);
 frame(p,3);assert(r->accept(0,p,sizeof(p),5,nullptr,record));assert(r->accept(0,p,sizeof(p),5,nullptr,record)&&r->duplicates==1);
 r->expire(104,nullptr,record);assert(order.size()==3);r->expire(105,nullptr,record);assert(order.back()==3&&r->timeouts==1&&r->gaps==2);
 frame(p,6);assert(r->accept(0,p,sizeof(p),106,nullptr,record));assert(r->bar(0,6,nullptr,record)&&order.back()==6);
 frame(p,40);assert(r->accept(0,p,sizeof(p),107,nullptr,record));assert(r->bar(0,40,nullptr,record)&&order.back()==40);
 frame(p,42);assert(r->accept(0,p,sizeof(p),108,nullptr,record));const auto count=order.size();r->reset();r->expire(999,nullptr,record);assert(order.size()==count);
 assert(!r->start(16,0,16)&&!r->start(0,0,65));
 // 64 MPDUs of 1015 bytes plus delimiters, FCS and alignment = 65535.
 // Reverse the order, including a 12-bit wrap, and force maximum reorder occupancy.
 uint8_t payload[1015]={};
 for(unsigned round=0;round<256;++round){
     unsigned base=(4091+64*round)&4095U;
     order.clear();assert(r->start(0,base,64));
     for(unsigned i=64;i--;){
         frame(payload,(base+i)&4095U);
         assert(r->accept(0,payload,sizeof(payload),1000+round,nullptr,record));
         if(i)assert(order.empty());
     }
     assert(order.size()==64);
     for(unsigned i=0;i<64;++i)assert(order[i]==((base+i)&4095U));
 }
 std::puts("RX reorder: 256 full-size HT windows passed");
 std::puts("RX reorder: 12-bit wrap, duplicates/old frames, holes/timeout/BAR/window advance, per-TID bounds and reset without releasing stale ciphertext passed");
}
