#include "AR9287Fixtures.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287Regulatory.hpp"
#include <cassert>
#include <cstdio>
int main(){
 namespace P=Ath9k::AR9287PowerControl;namespace A=Ath9k::AR9287Regulatory;namespace R=Ath9k::Regulatory;
 auto b=calibratedBoard();b.regulatoryDomain[0]=0x809c;
 for(unsigned i=0;i<3;++i)b.ctl[i].index=uint8_t(0x30U|(i==0?1U:i==1?2U:5U));
 b.ctlCount=4;b.ctl[3]=b.ctl[0];b.ctl[3].index=0x11;
 b.ctl[3].edges[1][1].channelBin=162;b.ctl[3].edges[1][2].channelBin=b.ctl[3].edges[1][3].channelBin=0;
 R::Decision decision;P::Plan plan;
 assert(A::prepare(b,"BR",12,20,decision,plan)==R::Result::Ready);
 const P::Policy all;assert(P::prepare(b,2467,all,plan)==P::Result::InvalidCTL);
 assert(A::passive(b,"BR",12,plan)==P::Result::OK&&!plan.transmitAllowed);
 for(auto v:plan.cck)assert(!v);
 for(auto v:plan.ofdm)assert(!v);
 for(auto v:plan.ht20)assert(!v);
 A::Coverage c;A::coverage(b,"BR",20,c,plan);assert(c.rx==0x1fff&&c.tx==0x1fff&&!plan.registers.count&&!plan.transmitAllowed);
 assert(A::passive(b,"US",13,plan)!=P::Result::OK&&!plan.transmitAllowed);
 // SD_NO_CTL/world retains strict minimum across the matching groups.
 b.regulatoryDomain[0]=0x60;A::coverage(b,"BR",20,c,plan);assert(!(c.rx&0x1800)&&!(c.tx&0x1800));
 // A bad selected-domain row still fails closed; no extra edges are read.
 b.regulatoryDomain[0]=0x809c;b.ctl[0].edges[1][0].channelBin=0;
 assert(A::passive(b,"BR",12,plan)==P::Result::InvalidCTL);
 assert(A::prepare(b,"BR",12,20,decision,plan)!=R::Result::Ready&&!plan.registers.count);
 puts("CTL domain: passive zero ceiling and final TX share selected EEPROM group; unrelated invalid group cannot remove BR channel12; world, bad selected CTL and US/13 stay blocked");
}
