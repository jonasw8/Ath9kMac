#include "../Ath9kMac/Hardware/80211/BlockAck.hpp"
#include <cassert>
#include <cstdio>
int main(){
 using namespace Ath9k;uint8_t caps[26]={};HT20::put16(caps,0);caps[3]=caps[4]=0xff;
 HT20::Peer peer;assert(peer.capabilities(caps,sizeof(caps))&&peer.rxMCS==255&&peer.advertisedMCS==65535);
 HT20::put16(caps,4);peer=HT20::Peer();assert(peer.capabilities(caps,sizeof(caps))&&peer.rxMCS==65535&&peer.smps==1);
 HT20::put16(caps,8);peer=HT20::Peer();assert(!peer.capabilities(caps,sizeof(caps)));
 BlockAck::State ba;uint8_t q[9],reply[9]={3,1};assert(ba.request(q,0,100,6));reply[2]=q[2];
 HT20::put16(reply+5,uint16_t(2U|(6U<<2)|(64U<<6)));HT20::put16(reply+7,100);
 assert(ba.response(reply,9,100)&&!ba.expire(202,6));
 ba.transmit(6).lastActivity=200;assert(!ba.expire(302,6)&&ba.expire(303,6)==1);
 assert(!ba.transmit(6).active&&!ba.transmit(6).disabled&&ba.expiredTX==1);
 assert(!ba.request(q,1,500,6)&&ba.request(q,1,1303,6));
 q[2]=9;HT20::put16(q+3,uint16_t(2U|(5U<<2)|(64U<<6)));HT20::put16(q+5,50);
 bool changed=false;unsigned tid=0;assert(ba.receiveRequest(q,9,reply,changed,tid,1500)==9&&changed&&tid==5);
 assert(HT20::le16(reply+7)==50&&!ba.expire(1551,5)&&ba.expire(1552,5)==2&&ba.expiredRX==1);
 uint8_t del[6];BlockAck::State::deletion(del,5,false);assert(HT20::le16(del+2)==(5U<<12)&&HT20::le16(del+4)==39);
 puts("SMPS and BA timers: static/dynamic/reserved capabilities, negotiated TU inactivity, refresh, per-TID expiry/DELBA and bounded renegotiation passed");
}
