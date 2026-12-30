#include "EthernetFrontendFixture.hpp"
static Ath9kEthernetController *nativeController=nullptr;
static uint8_t nestedFrame[64]={};
static void reentrantReceive(){
 familyInputObserver=nullptr;
 assert(nativeController->_flushingRX&&nativeController->receive(nativeController,nestedFrame,sizeof(nestedFrame)));
 // The framework still owns its old list until it returns.
 nativeController->flush(nativeController);assert(nativeController->_rxPending==1&&familyQueue.size()==4);
}
static void reentrantDisable(){
 familyInputObserver=nullptr;
 assert(nativeController->receive(nativeController,nestedFrame,sizeof(nestedFrame)));
 nativeController->disable(nativeController->_interface);
 assert(nativeController->_rxPending==1); // Current BSD list is still owned.
}
static void disappearIfnet(){
 familyInputObserver=nullptr;
 availableIfnet=nullptr;
}
int main(){
 Ath9kPCIDevice d;(void)ready(d);Ath9kEthernetController n;n.bind(&d);nativeController=&n;
 assert(n.start(&d)&&n._nativeRX&&n.enable(n._interface)==0);n.link(&n,true);
 uint8_t ether[64]={};memcpy(ether,v_sta,6);memcpy(ether+6,v_ap,6);ether[12]=8;memcpy(nestedFrame,ether,sizeof(ether));
 for(unsigned i=0;i<4;++i)assert(n.receive(&n,ether,sizeof(ether)));
 assert(n._rxPending==4&&familyQueue.empty()&&!taps);
 familyInputObserver=reentrantReceive;n.flush(&n);
 assert(modelBSDPackets==4&&modelBSDBytes==256&&n._rxSubmitted==4&&n._rxNativeFlushed==4&&n._rxPending==1);
 assert(n._rxSubmittedBytes==256&&netStats.inputPackets==4&&!n._rxQueueMismatch&&ifnetRefs==1);
 n.flush(&n);assert(modelBSDPackets==5&&!n._rxPending&&!ifnetRefs&&taps==5);
 // A transport that accepts packets without updating BSD stats reproduces
 // the physical F9 evidence; driver counters must not manufacture BSD counts.
 familyIgnoresStats=true;assert(n.receive(&n,ether,sizeof(ether)));n.flush(&n);
 assert(modelBSDPackets==5&&n._rxSubmitted==6&&n._rxNativeFlushed==6&&netStats.inputPackets==6);
 n.publish(&n);assert(properties["Ath9kFrontendRXInputErrnoValid"]==kOSBooleanFalse);
 familyIgnoresStats=false;
 allocationSlack=128;for(unsigned i=0;i<129;++i)assert(n.receive(&n,ether,sizeof(ether)));allocationSlack=0;
 assert(n._rxPending==1&&n._rxSubmitted==134&&!familyQueue.size());n.disable(n._interface);
 assert(n._rxSubmitted==135&&!n._rxPending&&!ifnetRefs&&allocatedPackets==freedPackets);
 assert(!n.receive(&n,ether,sizeof(ether)));
 assert(n.enable(n._interface)==0);n.link(&n,true);assert(n.receive(&n,ether,sizeof(ether)));
 familyInputObserver=reentrantDisable;n.flush(&n);
 assert(!n._enabled&&!n._rxPending&&!ifnetRefs&&allocatedPackets==freedPackets);
 n.stop(&d);n.free();
 Ath9kEthernetController immediate;immediate.bind(&d);d.setProperty("Ath9kNativeRXImmediate",true);
 assert(immediate.start(&d)&&immediate._immediateRX&&immediate.enable(immediate._interface)==0);
 immediate.link(&immediate,true);
 const auto packets=modelBSDPackets,bytes=modelBSDBytes;
 for(unsigned i=0;i<3;++i)assert(immediate.receive(&immediate,ether,sizeof(ether)));
 const auto original=availableIfnet;
 familyInputObserver=disappearIfnet;
 immediate.flush(&immediate);
 availableIfnet=original;
 assert(immediate._rxSubmitted==1&&immediate._rxSubmittedBytes==64&&immediate._rxNativeImmediate==1);
 assert(immediate._rxRejected==2&&immediate._rxNativeFlushed==0&&!immediate._rxPending&&!ifnetRefs);
 assert(modelBSDPackets==packets+1&&modelBSDBytes==bytes+64&&allocatedPackets==freedPackets);
 immediate.publish(&immediate);assert(immediate._rxBSDStatsValid&&immediate._rxBSDSamples==1);
 failBSDStats=true;immediate.publish(&immediate);
 assert(!immediate._rxBSDStatsValid&&!immediate._rxBSDIfIndex&&!immediate._rxBSDPackets);
 assert(immediate._rxBSDSamples==1&&!ifnetRefs);
 failBSDStats=false;immediate.stop(&d);immediate.free();
 d.stopPassiveRX("native-frontend-test");d.releasePassiveRX();
 puts("Native RX frontend: batch and immediate framing/BPF, partial handoff, isolated reentry, BSD sample validity and exact mbuf ownership passed");
}
