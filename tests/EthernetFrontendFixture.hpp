#pragma once
#include "StationAdapterFixture.hpp"
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wkeyword-macro"
#endif
#define private public
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#include "../Ath9kMac/macOS/Ath9kEthernetController.hpp"
#undef private
#include "../Ath9kMac/macOS/Ath9kEthernetController.cpp"
static size_t allocationSlack=0;
struct Packet {std::vector<uint8_t> bytes;size_t wire=0,offset=0,first=0,pklen=0;void *header=nullptr;mbuf_t next=nullptr;ifnet_t receive=nullptr;
 explicit Packet(size_t n):bytes(n+allocationSlack),wire(n),first(bytes.size()),pklen(bytes.size()){}};
static std::vector<Packet *> inputQueue;
static IONetworkStats netStats={};static unsigned freedPackets=0,allocatedPackets=0;
static uint64_t modelBSDPackets=0,modelBSDBytes=0;
static bool failAllocation=false,failCopy=false,failReference=false,failHeader=false,failSetData=false;
static int inputError=0,ifnetRefs=0;static unsigned inputCalls=0,taps=0;
static bool queueTargetExecuting=false;
static unsigned queueStops=0,queueFlushes=0;
static ifnet_t availableIfnet=reinterpret_cast<void *>(0x1000);
void IOService::registerService(){}
bool IONetworkController::init(OSDictionary *){return true;}
bool IONetworkController::configureInterface(IONetworkInterface *){return true;}
IOOutputQueue *IONetworkController::createOutputQueue(){return new IOOutputQueue;}
IOOutputQueue *IONetworkController::getOutputQueue()const{static IOOutputQueue queue;return &queue;}
UInt32 IONetworkController::outputPacket(mbuf_t,void *){return 0;}
IOReturn IONetworkController::enable(IONetworkInterface *){return 0;}IOReturn IONetworkController::disable(IONetworkInterface *){return 0;}
IOReturn IONetworkController::selectMedium(const IONetworkMedium *){return 0;}
const OSString *IONetworkController::newVendorString()const{return nullptr;}const OSString *IONetworkController::newModelString()const{return nullptr;}
bool IONetworkController::publishMediumDictionary(const OSDictionary *){return true;}
bool IONetworkController::attachInterface(IONetworkInterface **out,bool){*out=new IONetworkInterface;return configureInterface(*out);}
void IONetworkController::detachInterface(IONetworkInterface *i){delete i;}
bool IONetworkController::setCurrentMedium(const IONetworkMedium *){return true;}
bool IONetworkController::setLinkStatus(UInt32,const IONetworkMedium *,UInt64,OSObject *){return true;}
mbuf_t IONetworkController::allocatePacket(UInt32 n){if(failAllocation)return nullptr;++allocatedPackets;return new Packet(n);}
void IONetworkController::freePacket(mbuf_t m,IOOptionBits){++freedPackets;delete static_cast<Packet *>(m);}
IOReturn IOEthernetController::setMulticastMode(bool){return 0;}IOReturn IOEthernetController::setPromiscuousMode(bool){return 0;}
IOReturn IOEthernetController::setMulticastList(IOEthernetAddress *,UInt32){return 0;}
IOGatedOutputQueue *IOGatedOutputQueue::withTarget(IONetworkController *,IOWorkLoop *,UInt32){return new IOGatedOutputQueue;}
bool IOOutputQueue::start(){return true;}
bool IOOutputQueue::stop(){assert(!queueTargetExecuting);++queueStops;return true;}
bool IOOutputQueue::service(IOOptionBits){return true;}
UInt32 IOOutputQueue::flush(){++queueFlushes;return 0;}
IONetworkMedium *IONetworkMedium::medium(UInt32,UInt64,UInt32,UInt32,const char *){return new IONetworkMedium;}
bool IONetworkMedium::addMedium(OSDictionary *,const IONetworkMedium *){return true;}
const void *IONetworkData::getBuffer()const{return &netStats;}
IONetworkData *IONetworkInterface::getNetworkData(const char *)const{static IONetworkData data;return &data;}
ifnet_t IONetworkInterface::getIfnet()const{return availableIfnet;}
static std::vector<mbuf_t> familyQueue;
static void (*familyInputObserver)()=nullptr;
static bool familyIgnoresStats=false,failBSDStats=false;
static bool ignoreDirectStats=false,failStatIncrement=false;
static unsigned statIncrementCalls=0;
static UInt32 fixtureIndex=13;
int ifnet_stat_increment_in(ifnet_t ifp,UInt32 packets,UInt32 bytes,UInt32 errors){
 assert(ifp==availableIfnet&&ifnetRefs>0&&packets&&bytes&&!errors);
 ++statIncrementCalls;
 if(failStatIncrement)return 22;
 modelBSDPackets+=packets;modelBSDBytes+=bytes;return 0;
}
UInt32 IONetworkInterface::inputPacket(mbuf_t m,UInt32 length,unsigned flags,void *){
 auto *p=static_cast<Packet *>(m);
 assert((flags==0||flags==kInputOptionQueuePacket)&&!p->next&&length==p->wire&&p->first==length&&p->pklen==length&&!p->offset);
 bpf_tap_in(availableIfnet,DLT_EN10MB,m,nullptr,0);
 p->receive=availableIfnet;p->header=p->bytes.data();p->offset=14;p->first=p->pklen=length-14;
 if(flags){familyQueue.push_back(m);return 0;}
 assert(familyQueue.empty());
 ifnet_stat_increment_param delta={};delta.packets_in=1;delta.bytes_in=length;
 const auto packetsBefore=modelBSDPackets,bytesBefore=modelBSDBytes;
 (void)ifnet_input(availableIfnet,m,&delta);
 if(familyIgnoresStats){modelBSDPackets=packetsBefore;modelBSDBytes=bytesBefore;}
 if(familyInputObserver)familyInputObserver();
 return 1;
}
UInt32 IONetworkInterface::flushInputQueue(){
 const auto count=unsigned(familyQueue.size());if(!count)return 0;
 mbuf_t head=familyQueue.front();unsigned bytes=0;
 for(unsigned i=0;i<count;++i){auto *p=static_cast<Packet *>(familyQueue[i]);p->next=i+1<count?familyQueue[i+1]:nullptr;bytes+=unsigned(p->wire);}
 // Deliberately retain the framework list until after the handoff, as in
 // IONetworkInterface. Reentrant RX must stay on the driver's other list.
 if(familyInputObserver)familyInputObserver();
 ifnet_stat_increment_param delta={};delta.packets_in=count;delta.bytes_in=bytes;
 const auto packetsBefore=modelBSDPackets,bytesBefore=modelBSDBytes;
 (void)ifnet_input(availableIfnet,head,&delta);
 if(familyIgnoresStats){modelBSDPackets=packetsBefore;modelBSDBytes=bytesBefore;}
 assert(familyQueue.size()==count);familyQueue.clear();return count;
}
int ifnet_reference(ifnet_t ifp){assert(ifp==availableIfnet);if(failReference)return 6;++ifnetRefs;return 0;}
int ifnet_release(ifnet_t){assert(ifnetRefs>0);--ifnetRefs;return 0;}
int ifnet_input(ifnet_t ifp,mbuf_t head,const ifnet_stat_increment_param *delta){
 assert(ifp==availableIfnet&&ifnetRefs>0);++inputCalls;unsigned packets=0,bytes=0;
 while(head){auto *p=static_cast<Packet *>(head);auto next=p->next;
  assert(p->offset==14&&p->pklen==p->wire-14&&p->first==p->pklen);
  assert(p->header==p->bytes.data()&&p->receive==ifp);
  ++packets;bytes+=unsigned(p->wire);delete p;++freedPackets;head=next;}
 if(!delta)return inputError; // explicit accounting owner receives no automatic credit
 assert(packets==delta->packets_in&&bytes==delta->bytes_in);
 if(!inputError&&!ignoreDirectStats){modelBSDPackets+=packets;modelBSDBytes+=bytes;}return inputError;
}
int ifnet_stat(ifnet_t,ifnet_stats_param *s){*s={};s->packets_in=modelBSDPackets;s->bytes_in=modelBSDBytes;return failBSDStats?6:0;}
void bpf_tap_in(ifnet_t ifp,UInt32 type,mbuf_t m,void *header,size_t n){
 auto *p=static_cast<Packet *>(m);assert(ifp==availableIfnet&&type==DLT_EN10MB&&!header&&!n&&!p->offset&&p->pklen==p->wire&&p->first==p->wire);++taps;
}
UInt32 ifnet_index(ifnet_t){return fixtureIndex;}
mbuf_t mbuf_next(mbuf_t){return nullptr;}
void mbuf_setlen(mbuf_t m,size_t n){static_cast<Packet *>(m)->first=n;}
void *mbuf_data(mbuf_t m){auto *p=static_cast<Packet *>(m);return p->bytes.data()+p->offset;}
size_t mbuf_len(mbuf_t m){return static_cast<Packet *>(m)->first;}
int mbuf_setdata(mbuf_t m,void *data,size_t n){if(failSetData)return 22;auto *p=static_cast<Packet *>(m);p->offset=static_cast<uint8_t *>(data)-p->bytes.data();p->first=n;return 0;}
void mbuf_pkthdr_setlen(mbuf_t m,size_t n){static_cast<Packet *>(m)->pklen=n;}
int mbuf_pkthdr_setrcvif(mbuf_t m,ifnet_t i){if(failHeader)return 22;static_cast<Packet *>(m)->receive=i;return 0;}
void mbuf_pkthdr_setheader(mbuf_t m,void *h){static_cast<Packet *>(m)->header=h;}
void mbuf_setnextpkt(mbuf_t m,mbuf_t next){static_cast<Packet *>(m)->next=next;}
mbuf_t mbuf_nextpkt(mbuf_t m){return static_cast<Packet *>(m)->next;}
size_t mbuf_pkthdr_len(mbuf_t m){return static_cast<Packet *>(m)->pklen;}
int mbuf_copydata(mbuf_t m,size_t off,size_t n,void *p){memcpy(p,static_cast<Packet *>(m)->bytes.data()+off,n);return 0;}
int mbuf_copyback(mbuf_t m,size_t off,size_t n,const void *p,int){if(failCopy)return -1;memcpy(static_cast<Packet *>(m)->bytes.data()+off,p,n);return 0;}
