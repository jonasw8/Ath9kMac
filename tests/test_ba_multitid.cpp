#include "../Ath9kMac/Hardware/80211/BlockAck.hpp"
#include "../Ath9kMac/Hardware/80211/RXReorder.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
namespace B=Ath9k::BlockAck;namespace H=Ath9k::HT20;
static std::vector<unsigned> order;
static void delivered(void *,const uint8_t *p,size_t){order.push_back(H::le16(p+22)>>4);}
int main(){
 B::State b;uint8_t q[16][9]={},response[9]={3,1};
 for(unsigned tid=0;tid<16;++tid){assert(b.request(q[tid],uint16_t(4090-tid),100,tid)==9);
  assert(((H::le16(q[tid]+3)>>2)&15U)==tid&&(H::le16(q[tid]+3)>>6)==64);}
 for(unsigned tid=0;tid<16;++tid){response[2]=q[tid][2];H::put16(response+5,uint16_t(2U|(tid<<2)|(64U<<6)));
  assert(b.response(response,9)&&b.transmit(tid).active&&b.transmit(tid).window==64);}
 uint8_t del[6]={3,2};unsigned tid=0;bool originator=false;H::put16(del+2,6U<<12);
 assert(b.receiveDelete(del,6,tid,originator)&&tid==6&&!originator&&b.transmit(6).disabled&&b.tx.active&&b.transmit(5).active);
 b.reset();for(unsigned i=0;i<3;++i){assert(b.request(q[6],0,100+i*201,6));b.waiting(301+i*201,6);}
 assert(b.transmit(6).disabled&&!b.tx.disabled&&!b.transmit(5).disabled);
 // Only an identical ADDBA retry is idempotent. A changed window must
 // reconfigure RX even when the peer reuses its token and initial SSN.
 uint8_t rx[9]={3,0,7},answer[9];bool changed=false;unsigned receiveTID=0;
 H::put16(rx+3,uint16_t(2U|(6U<<2)|(64U<<6)));H::put16(rx+7,4090U<<4);
 assert(b.receiveRequest(rx,9,answer,changed,receiveTID)==9&&changed&&b.rx[6].window==64);
 assert(b.receiveRequest(rx,9,answer,changed,receiveTID)==9&&!changed);
 H::put16(rx+3,uint16_t(2U|(6U<<2)|(8U<<6)));
 assert(b.receiveRequest(rx,9,answer,changed,receiveTID)==9&&changed&&b.rx[6].window==8);
 assert(b.receiveRequest(rx,9,answer,changed,receiveTID)==9&&!changed);
 auto reorder=std::make_unique<Ath9k::RXReorder::State>();assert(reorder->start(6,4090,64));
 uint8_t frame[64]={0x88,2};frame[24]=6;
 for(unsigned i=64;i;--i){const auto seq=(4090+i-1)&4095U;H::put16(frame+22,uint16_t(seq<<4));
  assert(reorder->accept(6,frame,sizeof(frame),100,nullptr,delivered));}
 assert(order.size()==64);for(unsigned i=0;i<64;++i)assert(order[i]==((4090+i)&4095U));
 assert(reorder->tids[6].head==58&&!reorder->tids[0].active);reorder->reset();
 puts("BA multi-TID: sixteen independent TX agreements/tokens/timeouts/DELBA and 64-slot reverse-order RX across sequence wrap passed");
}
