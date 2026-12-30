#include "EthernetFrontendFixture.hpp"
static Ath9kEthernetController *faultFrontend=nullptr;
int main(){
 Ath9kPCIDevice d;auto *r=ready(d);Ath9kEthernetController n;n.bind(&d);
 d.setProperty("Ath9kNativeRX",false);assert(n.start(&d)&&n.enable(n._interface)==0);n.link(&n,true);
 uint8_t ether[64]={},raw[2048];memcpy(ether,v_sta,6);memcpy(ether+6,v_ap,6);ether[12]=8;
 // The IOGatedOutputQueue consumer cannot wait for itself after a
 // synchronous radio failure, even if a subsequent link-up arrives early.
 faultFrontend=&n;
 txDMAWriteObserver=[](UInt64,const void *,UInt64){
     txDMAWriteObserver=nullptr;
     auto *frontend=faultFrontend;
     frontend->link(frontend,false);
     assert(!frontend->_link&&frontend->_outputStopPending);
     frontend->link(frontend,true);
     assert(frontend->_link&&frontend->_outputStopPending);
 };
 auto *out=n.allocatePacket(sizeof(ether));
 memcpy(static_cast<Packet *>(out)->bytes.data(),ether,sizeof(ether));
 memcpy(static_cast<Packet *>(out)->bytes.data(),v_ap,6);
 memcpy(static_cast<Packet *>(out)->bytes.data()+6,v_sta,6);
 const auto stops=queueStops,flushes=queueFlushes;
 queueTargetExecuting=true;
 assert(n.outputPacket(out,nullptr)==kIOReturnOutputSuccess);
 assert(n._outputStopPending&&queueStops==stops&&queueFlushes==flushes);
 // An mbuf left in IONetworkFamily's queue belongs to the previous link.
 assert(n.outputPacket(n.allocatePacket(sizeof(ether)),nullptr)==kIOReturnOutputDropped);
 queueTargetExecuting=false;
 const auto *timer=n._outputTimer;
 assert(timerDeadlines.erase(timer)==1);
 timerActions[timer](&n,n._outputTimer);
 assert(!n._outputStopPending&&queueStops==stops+1&&queueFlushes==flushes+1);
 faultFrontend=nullptr;
 const auto length=fromAP(ether,sizeof(ether),raw);
 for(unsigned i=0;i<4;++i)packet(r,i,raw,length);
 d.drainPassiveRX(4);assert(inputQueue.empty()&&modelBSDPackets==4&&modelBSDBytes==256);
 assert(n._rxOffered==4&&n._rxQueued==4&&n._rxSubmitted==4&&n._rxSubmittedBytes==256&&n._rxFlushes==1);
 assert(netStats.inputPackets==4&&r->ethernetRX==4&&!n._rxQueueMismatch);
 failAllocation=true;packet(r,4,raw,length);d.drainPassiveRX(1);failAllocation=false;
 assert(n._rxAllocationErrors==1&&r->ethernetRX==4&&netStats.inputErrors==1);
 failCopy=true;packet(r,5,raw,length);d.drainPassiveRX(1);failCopy=false;
 assert(n._rxCopyErrors==1&&r->ethernetRX==4&&netStats.inputErrors==2);
 // An error after a queued frame must still execute the drain's flush guard.
 packet(r,6,raw,length);packet(r,7,raw,length);failDMAReadAt=dmaReads+5;
 d.drainPassiveRX(2);failDMAReadAt=0;
 assert(inputQueue.empty()&&n._rxSubmitted==5&&netStats.inputPackets==5);
 r->engine.failure=false;
 assert(n.receive(&n,ether,sizeof(ether))&&n._rxPending==1);n.link(&n,false);
 assert(!n._rxPending&&inputQueue.empty()&&n._rxSubmitted==6);
 assert(!n.receive(&n,ether,sizeof(ether))&&n._rxStateDrops==1);
 n.link(&n,true);assert(n.receive(&n,ether,sizeof(ether)));assert(n.disable(n._interface)==0);
 assert(inputQueue.empty()&&n._rxSubmitted==7&&modelBSDBytes==448);
 n.publish(&n);assert(numbers[static_cast<OSNumber *>(properties["Ath9kFrontendRXSubmitted"])]==7);
 assert(n.enable(n._interface)==0);n.link(&n,true);
 inputError=22;assert(n.receive(&n,ether,sizeof(ether)));n.flush(&n);inputError=0;
 assert(n._rxInputErrors==1&&n._rxRejected==1&&n._rxSubmitted==7&&n._rxLastInputError==22);
 assert(!n._rxPending&&!ifnetRefs&&modelBSDPackets==7&&n._rxBSDStatsValid&&n._rxBSDPackets==7);
 failReference=true;assert(!n.receive(&n,ether,sizeof(ether)));failReference=false;
 availableIfnet=nullptr;assert(!n.receive(&n,ether,sizeof(ether)));availableIfnet=reinterpret_cast<void *>(0x1000);
 assert(n._rxInterfaceErrors==2&&!ifnetRefs&&inputCalls==5&&taps==8);
 // Native allocation may return more capacity and larger initial lengths.
 // BSD and BPF must receive only the actual Ethernet frame and its deltas.
 allocationSlack=128;assert(n.receive(&n,ether,sizeof(ether)));n.flush(&n);allocationSlack=0;
 assert(modelBSDPackets==8&&modelBSDBytes==512&&!ifnetRefs);
 failHeader=true;assert(!n.receive(&n,ether,sizeof(ether)));failHeader=false;
 failSetData=true;assert(!n.receive(&n,ether,sizeof(ether)));failSetData=false;
 assert(n._rxHeaderErrors==2&&!ifnetRefs&&!n._rxPending);
 // The automatic batch boundary and final stop drain own separate lists.
 for(unsigned i=0;i<129;++i)assert(n.receive(&n,ether,sizeof(ether)));
 assert(n._rxPending==1&&modelBSDPackets==136&&ifnetRefs==1);
 n.stop(&d);assert(modelBSDPackets==137&&modelBSDBytes==137*64&&!ifnetRefs);
 assert(allocatedPackets==freedPackets);n.free();
 d.stopPassiveRX("frontend-done");d.releasePassiveRX();
 std::puts("Actual Ethernet frontend: BSD handoff and mbuf ownership, link/disable RX flush and deferred TX queue stop on reentrant link drop passed");
}
