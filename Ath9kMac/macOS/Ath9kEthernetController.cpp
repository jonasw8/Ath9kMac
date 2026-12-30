#include "Ath9kEthernetController.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/network/IONetworkMedium.h>
#include <IOKit/network/IOEthernetStats.h>
#include <IOKit/network/IONetworkStats.h>
#include <IOKit/network/IONetworkData.h>
#include <sys/kpi_mbuf.h>
// This SDK's bpf.h does not provide its own C++ linkage guards. The kernel
// exports the C KPI _bpf_tap_in, not a C++-mangled function of that name.
extern "C" {
#include <net/bpf.h>
}
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSString.h>
namespace {
constexpr char kAdapterDisplayName[]="Ath9k WLAN Adapter";
constexpr UInt64 kHT20NominalBitsPerSecond=144444000;
void publishAdapterIdentity(IOService *service){
    // configd SCNetworkInterface::update_interface_name searches Product
    // Name on the interface and parents. Publish before registerService().
    service->setProperty("Product Name",kAdapterDisplayName);
    service->setProperty("IOModel",kAdapterDisplayName);
    service->setProperty("IOUserVisibleName",kAdapterDisplayName);
}
}
#define super IOEthernetController
OSDefineMetaClassAndStructors(Ath9kEthernetController,IOEthernetController)
IOWorkLoop *Ath9kEthernetController::getWorkLoop()const{return _sharedWorkLoop;}
IOOutputQueue *Ath9kEthernetController::createOutputQueue(){return IOGatedOutputQueue::withTarget(this,getWorkLoop(),256);}
bool Ath9kEthernetController::start(IOService *provider){
    if(!_owner||!getWorkLoop()||!super::start(provider))return false;
    publishAdapterIdentity(this);
    _repairRXStats=_owner->getProperty("Ath9kRepairRXStats")!=kOSBooleanFalse;
    _nativeRX=_owner->getProperty("Ath9kNativeRX")!=kOSBooleanFalse;
    _immediateRX=_nativeRX&&_owner->getProperty("Ath9kNativeRXImmediate")==kOSBooleanTrue;
    _queue=getOutputQueue();
    auto *media=OSDictionary::withCapacity(1);
    auto *m=IONetworkMedium::medium(kIOMediumEthernetAuto,kHT20NominalBitsPerSecond);
    if(!media||!m){if(media)media->release();if(m)m->release();super::stop(provider);return false;}
    IONetworkMedium::addMedium(media,m);const bool published=publishMediumDictionary(media);
    _medium=m;m->release();media->release();
    if(!_queue||!published){super::stop(provider);return false;}
    _outputTimer=IOTimerEventSource::timerEventSource(this,outputTimerFired);
    if(!_outputTimer||getWorkLoop()->addEventSource(_outputTimer)!=kIOReturnSuccess){
        if(_outputTimer)_outputTimer->release();
        _outputTimer=nullptr;
        super::stop(provider);return false;
    }
    if(!attachInterface(&_interface,false)){
        getWorkLoop()->runAction(removeOutputTimerAction,this);
        super::stop(provider);return false;
    }
    setCurrentMedium(_medium);setLinkStatus(kIONetworkLinkValid);
    const Ath9kNetworkSink sink{this,nullptr,link,writable,receive,flush,publish};_owner->networkSink(sink);
    _interface->registerService();registerService();return true;
}
void Ath9kEthernetController::stop(IOService *provider){
    _enabled=false;
    if(_owner){_owner->networkEnable(false);_owner->networkSink(Ath9kNetworkSink());}
    if(getWorkLoop()){
        getWorkLoop()->runAction(removeOutputTimerAction,this);
        getWorkLoop()->runAction(drainInputAction,this);
    }
    if(_queue){_queue->stop();_queue->flush();}
    publish(this);
    if(_interface){detachInterface(_interface);_interface=nullptr;}
    _stats=nullptr;
    _enabled=_link=false;_queue=nullptr;_medium=nullptr;super::stop(provider);_owner=nullptr;
}
void Ath9kEthernetController::free(){
    // Network clients may outlive stop/detach. Keep the shared workloop
    // alive through the base controller's final event-source teardown.
    IOWorkLoop *loop=_sharedWorkLoop;super::free();if(loop)loop->release();
}
bool Ath9kEthernetController::configureInterface(IONetworkInterface *i){
    if(!super::configureInterface(i))return false;
    publishAdapterIdentity(i);
    auto *data=i->getNetworkData(kIONetworkStatsKey);
    _stats=data?static_cast<IONetworkStats *>(const_cast<void *>(data->getBuffer())):nullptr;return _stats!=nullptr;
}
IOReturn Ath9kEthernetController::getHardwareAddress(IOEthernetAddress *a){
    return a&&_owner&&_owner->networkMAC(a->bytes)?kIOReturnSuccess:kIOReturnNotReady;
}
IOReturn Ath9kEthernetController::enable(IONetworkInterface *){
    if(!_owner||!_owner->networkEnable(true))return kIOReturnNotReady;
    _enabled=true;startOutputQueue();return kIOReturnSuccess;
}
IOReturn Ath9kEthernetController::disable(IONetworkInterface *){
    _enabled=false;
    if(_owner)_owner->networkEnable(false);
    if(getWorkLoop())getWorkLoop()->runAction(drainInputAction,this);
    _enabled=false;stopOutputQueue();
    return kIOReturnSuccess;
}
UInt32 Ath9kEthernetController::outputPacket(mbuf_t m,void *){
    struct OutputScope {
        bool &active;
        const bool previous;
        ~OutputScope(){active=previous;}
    } scope{_inOutputPacket,_inOutputPacket};
    _inOutputPacket=true;
    const size_t n=mbuf_pkthdr_len(m);
    if(!_enabled||!_link||_outputStopPending||n<14||n>sizeof(_packet)||mbuf_copydata(m,0,n,_packet)){
        if(_stats)++_stats->outputErrors;
        freePacket(m);return kIOReturnOutputDropped;
    }
    // On backpressure the output queue retains the original mbuf.
    const auto result=_owner->networkOutputStatus(_packet,n);
    if(result==kIOReturnNoResources)return kIOReturnOutputStall;
    if(result!=kIOReturnSuccess){if(_stats)++_stats->outputErrors;freePacket(m);return kIOReturnOutputDropped;}
    if(_stats)++_stats->outputPackets;
    freePacket(m);return kIOReturnOutputSuccess;
}
bool Ath9kEthernetController::receive(void *ctx,const uint8_t *p,size_t n){
    auto *d=static_cast<Ath9kEthernetController *>(ctx);++d->_rxOffered;
    if(!d->_enabled||!d->_link||!d->_interface||!p||n<14||n>1514){++d->_rxStateDrops;return false;}
    if(d->_rxPending>=256){++d->_rxQueueFullDrops;if(d->_stats)++d->_stats->inputErrors;return false;}
    mbuf_t m=d->allocatePacket(static_cast<UInt32>(n));
    if(!m){++d->_rxAllocationErrors;if(d->_stats)++d->_stats->inputErrors;return false;}
    if(mbuf_copyback(m,0,n,p,MBUF_DONTWAIT)){
        ++d->_rxCopyErrors;if(d->_stats)++d->_stats->inputErrors;d->freePacket(m);return false;
    }
    auto ifp=d->_interface->getIfnet();
    if(!ifp||(d->_rxIfnet&&d->_rxIfnet!=ifp)){
        ++d->_rxInterfaceErrors;d->freePacket(m);return false;
    }
    if(!d->_rxIfnet){
        if(ifnet_reference(ifp)){++d->_rxInterfaceErrors;d->freePacket(m);return false;}
        d->_rxIfnet=ifp;
        // Freeze framing and the accounting owner when this list is born.
        // Never convert a native list that is already queued.
        d->_manualBatch=d->_rxAccounting.forwardOnly&&
            d->_rxAccounting.index==ifnet_index(ifp);
    }
    // The public ifnet_input KPI consumes the packet list on success AND
    // error. Only one owner may account for each list.
    // Unlike IONetworkInterface::flushInputQueue it returns an
    // errno from the BSD handoff, rather than merely the queued count.
    // Match the Ethernet framing performed by IONetworkInterface: BPF sees
    // the full frame, ether_demux sees its header via pkthdr_header, and the
    // packet data/length begin after that header. mbuf chains remain valid.
    // allocatePacket promises at least the requested capacity; explicitly
    // normalize packet lengths rather than assuming its initial lengths.
    size_t remaining=n;
    if(!mbuf_next(m)){mbuf_setlen(m,n);remaining=0;}
    else for(auto part=m;part;part=mbuf_next(part)){const auto length=mbuf_len(part)<remaining?mbuf_len(part):remaining;
        mbuf_setlen(part,length);remaining-=length;}
    mbuf_pkthdr_setlen(m,n);
    auto *header=static_cast<uint8_t *>(mbuf_data(m));const auto first=mbuf_len(m);
    if(remaining||!header||first<14||mbuf_pkthdr_setrcvif(m,ifp)){
        ++d->_rxHeaderErrors;d->freePacket(m);
        if(!d->_rxPending){ifnet_release(d->_rxIfnet);d->_rxIfnet=nullptr;}return false;
    }
    if(!d->_nativeRX||d->_manualBatch){
    bpf_tap_in(ifp,DLT_EN10MB,m,nullptr,0);
    mbuf_pkthdr_setheader(m,header);mbuf_pkthdr_setlen(m,n-14);
    if(mbuf_setdata(m,header+14,first-14)){
        ++d->_rxHeaderErrors;d->freePacket(m);
        if(!d->_rxPending){ifnet_release(d->_rxIfnet);d->_rxIfnet=nullptr;}return false;
    }
    } // Native inputPacket owns the Ethernet header/BPF conversion.
    mbuf_setnextpkt(m,nullptr);
    if(d->_rxTail)mbuf_setnextpkt(d->_rxTail,m);else d->_rxHead=m;
    d->_rxTail=m;++d->_rxQueued;++d->_rxPending;d->_rxPendingBytes+=n;
    if(d->_rxPending>=128&&!d->_flushingRX)flush(d);
    return true;
}
void Ath9kEthernetController::flush(void *ctx){
    auto *d=static_cast<Ath9kEthernetController *>(ctx);
    if(!d->_rxPending||d->_flushingRX)return;
    d->_flushingRX=true;struct Guard{bool &v;~Guard(){v=false;}} guard{d->_flushingRX};
    const auto count=d->_rxPending;const auto bytes=d->_rxPendingBytes;
    auto head=d->_rxHead;auto ifp=d->_rxIfnet;
    d->_rxPending=0;d->_rxPendingBytes=0;d->_rxHead=d->_rxTail=nullptr;d->_rxIfnet=nullptr;
    const auto before=d->_rxSubmitted;
    const bool manual=d->_manualBatch;
    ++d->_rxFlushes;
    if(d->_nativeRX&&!manual){
        // The framework owns framing, BPF and its BSD input queue. Keep
        // newly received packets on OUR detached software list if BSD reenters
        // this workloop while flushInputQueue is still using its own list.
        auto *interface=d->_interface;if(interface)interface->retain();
        unsigned queued=0,submitted=0;
        uint64_t queuedBytes=0,submittedBytes=0;
        const IOOptionBits options=d->_immediateRX?0U:IOOptionBits(IONetworkInterface::kInputOptionQueuePacket);
        while(head){auto next=mbuf_nextpkt(head);mbuf_setnextpkt(head,nullptr);
            if(!interface||d->_interface!=interface||interface->getIfnet()!=ifp){
                ++d->_rxInterfaceErrors;++d->_rxRejected;d->freePacket(head);
            }
            else{const auto n=mbuf_pkthdr_len(head);
                const auto result=interface->inputPacket(head,UInt32(n),options);
                if(d->_immediateRX&&result==1){++submitted;submittedBytes+=n;++d->_rxNativeImmediate;}
                else if(!d->_immediateRX&&result==0){++queued;queuedBytes+=n;}
                else{++d->_rxQueueMismatch;++d->_rxNativeUnconfirmed;}
            }
            head=next;
        }
        const auto flushed=queued&&interface?interface->flushInputQueue():0U;
        d->_rxNativeFlushed+=flushed;d->_rxLastInputError=0;
        if(flushed==queued){submitted+=flushed;submittedBytes+=queuedBytes;}
        else{++d->_rxQueueMismatch;d->_rxNativeUnconfirmed+=queued;}
        // Count the exact lengths of the frames the framework reports as
        // handed off. BSD separately owns ifnet's packet and byte counters.
        d->_rxSubmitted+=submitted;d->_rxSubmittedBytes+=submittedBytes;
        if(d->_stats)d->_stats->inputPackets+=submitted;
        if(interface)interface->release();
    }else{
        struct ifnet_stat_increment_param delta={};delta.packets_in=count;delta.bytes_in=UInt32(bytes);
        // ifnet_input accepts a null stats pointer. On persistent stalls
        // switch *future* lists to that form and explicitly credit successful
        // handoffs once. Never replay a delta previously supplied to XNU.
        const int error=ifnet_input(ifp,head,manual?nullptr:&delta);d->_rxLastInputError=error;
        if(error){++d->_rxInputErrors;d->_rxRejected+=count;if(d->_stats)d->_stats->inputErrors+=count;}
        else{
            d->_rxSubmitted+=count;d->_rxSubmittedBytes+=bytes;
            if(d->_stats)d->_stats->inputPackets+=count;
            if(manual){
                auto &a=d->_rxAccounting;
                if(!d->_interface||d->_interface->getIfnet()!=ifp||ifnet_index(ifp)!=a.index){
                    ++d->_rxBSDCorrectionFailures;a.stop("interface-changed");
                }else if(ifnet_stat_increment_in(ifp,count,UInt32(bytes),0)){
                    ++d->_rxBSDCorrectionFailures;a.stop("increment-failed");
                }else{
                    ++d->_rxBSDCorrections;d->_rxBSDCorrectedPackets+=count;
                    d->_rxBSDCorrectedBytes+=bytes;
                }
            }
        }
    }
    if(d->_repairRXStats&&d->_rxSubmitted>before&&d->_interface&&d->_interface->getIfnet()==ifp){
        auto &a=d->_rxAccounting;
        const auto index=ifnet_index(ifp);
        if(index!=a.index){a=BSDAccounting();a.index=index;}
        if(index&&!a.stopped){
            a.accepted+=d->_rxSubmitted-before;
        }
    }
    ifnet_release(ifp);
    // A reentrant disable/link-down/stop cannot flush the detached NEW list
    // while the framework still owns its old one. Drain that canceled list
    // here so no mbuf or ifnet reference waits for a callback after teardown.
    if(!d->_enabled||!d->_link||!d->_interface){
        auto canceled=d->_rxHead;const auto canceledIfnet=d->_rxIfnet;
        d->_rxStateDrops+=d->_rxPending;
        d->_rxPending=0;d->_rxPendingBytes=0;d->_rxHead=d->_rxTail=nullptr;d->_rxIfnet=nullptr;
        while(canceled){auto next=mbuf_nextpkt(canceled);mbuf_setnextpkt(canceled,nullptr);d->freePacket(canceled);canceled=next;}
        if(canceledIfnet)ifnet_release(canceledIfnet);
    }
}
IOReturn Ath9kEthernetController::drainInputAction(OSObject *owner,void *,void *,void *,void *){
    flush(static_cast<Ath9kEthernetController *>(owner));return kIOReturnSuccess;
}
void Ath9kEthernetController::checkRXAccounting(ifnet_t ifp,struct ifnet_stats_param &stats){
    auto &a=_rxAccounting;
    if(!_repairRXStats||a.stopped||_flushingRX||!a.index)return;
    if(ifnet_index(ifp)!=a.index){a.stop("interface-changed");return;}
    if(a.forwardOnly)return;
    if(stats.dropped){a.stop("bsd-drops");return;}
    if(stats.packets_in||stats.bytes_in){
        a.stop(stats.packets_in&&stats.bytes_in?"bsd-counting":"bsd-partial-or-reset");return;
    }
    if(!_link||!_enabled){a.samples=0;return;}
    if(a.accepted<32)return;
    UInt64 ticks=0,nanos=0;
    clock_get_uptime(&ticks);absolutetime_to_nanoseconds(ticks,&nanos);
    const auto now=nanos/1000000U;
    if(!a.samples||now<a.sinceMs){a.sinceMs=now;a.samples=1;return;}
    if(a.samples<3)++a.samples;
    if(a.samples<3||now-a.sinceMs<3000||_rxPending)return;
    struct ifnet_stats_param fresh={};
    if(ifnet_stat(ifp,&fresh)||fresh.packets_in||fresh.bytes_in||fresh.dropped||
       !_interface||_interface->getIfnet()!=ifp||ifnet_index(ifp)!=a.index){
        a.stop("fresh-check-failed");return;
    }
    // Old native credits can still arrive arbitrarily late. There is no
    // sound deadline at which to assume ownership of earlier submissions.
    a.forwardOnly=true;a.samples=0;a.reason="forward-only";
}
void Ath9kEthernetController::publish(void *ctx){
    auto *d=static_cast<Ath9kEthernetController *>(ctx);
    auto ifp=d->_interface?d->_interface->getIfnet():nullptr;
    d->_rxBSDStatsValid=false;
    if(ifp&&ifnet_reference(ifp)==0){struct ifnet_stats_param stats={};
        d->_rxBSDStatsValid=ifnet_stat(ifp,&stats)==0&&d->_interface&&d->_interface->getIfnet()==ifp;
        if(d->_rxBSDStatsValid)d->checkRXAccounting(ifp,stats);
        if(d->_rxBSDStatsValid){d->_rxBSDPackets=stats.packets_in;d->_rxBSDBytes=stats.bytes_in;
            d->_rxBSDTXPackets=stats.packets_out;d->_rxBSDDropped=stats.dropped;d->_rxBSDNoProtocol=stats.no_protocol;
            d->_rxBSDIfIndex=ifnet_index(ifp);++d->_rxBSDSamples;}
        ifnet_release(ifp);
    }
    if(!d->_rxBSDStatsValid){
        d->_rxAccounting.samples=0;
        d->_rxBSDPackets=d->_rxBSDBytes=d->_rxBSDTXPackets=d->_rxBSDDropped=d->_rxBSDNoProtocol=0;
        d->_rxBSDIfIndex=0;
    }
#define FRONTEND_NUMBER(key,value) d->setProperty(key,static_cast<UInt64>(d->value),64)
    FRONTEND_NUMBER("Ath9kFrontendRXOffered",_rxOffered);
    FRONTEND_NUMBER("Ath9kFrontendRXQueued",_rxQueued);
    FRONTEND_NUMBER("Ath9kFrontendRXSubmitted",_rxSubmitted);
    FRONTEND_NUMBER("Ath9kFrontendRXSubmittedBytes",_rxSubmittedBytes);
    FRONTEND_NUMBER("Ath9kFrontendRXStateDrops",_rxStateDrops);
    FRONTEND_NUMBER("Ath9kFrontendRXAllocationErrors",_rxAllocationErrors);
    FRONTEND_NUMBER("Ath9kFrontendRXCopyErrors",_rxCopyErrors);
    FRONTEND_NUMBER("Ath9kFrontendRXFlushes",_rxFlushes);
    FRONTEND_NUMBER("Ath9kFrontendRXQueueMismatch",_rxQueueMismatch);
    FRONTEND_NUMBER("Ath9kFrontendRXPending",_rxPending);
    FRONTEND_NUMBER("Ath9kFrontendRXInputErrors",_rxInputErrors);
    FRONTEND_NUMBER("Ath9kFrontendRXRejected",_rxRejected);
    FRONTEND_NUMBER("Ath9kFrontendRXHeaderErrors",_rxHeaderErrors);
    FRONTEND_NUMBER("Ath9kFrontendRXInterfaceErrors",_rxInterfaceErrors);
    FRONTEND_NUMBER("Ath9kFrontendRXNativeFlushed",_rxNativeFlushed);
    FRONTEND_NUMBER("Ath9kFrontendRXNativeUnconfirmed",_rxNativeUnconfirmed);
    FRONTEND_NUMBER("Ath9kFrontendRXNativeImmediate",_rxNativeImmediate);
    FRONTEND_NUMBER("Ath9kFrontendRXQueueFullDrops",_rxQueueFullDrops);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDSamples",_rxBSDSamples);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDCorrections",_rxBSDCorrections);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDCorrectedPackets",_rxBSDCorrectedPackets);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDCorrectedBytes",_rxBSDCorrectedBytes);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDCorrectionFailures",_rxBSDCorrectionFailures);
    d->setProperty("Ath9kFrontendRXIONetworkPackets",static_cast<UInt64>(d->_stats?d->_stats->inputPackets:0),64);
    d->setProperty("Ath9kFrontendRXInputErrnoValid",!d->_nativeRX);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDPackets",_rxBSDPackets);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDBytes",_rxBSDBytes);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDTXPackets",_rxBSDTXPackets);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDDropped",_rxBSDDropped);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDNoProtocol",_rxBSDNoProtocol);
    FRONTEND_NUMBER("Ath9kFrontendRXBSDIfIndex",_rxBSDIfIndex);
    FRONTEND_NUMBER("Ath9kFrontendRXLastInputErrno",_rxLastInputError);
    const auto &account=d->_rxAccounting;
    const char *state=!d->_repairRXStats?"disabled":!d->_rxBSDStatsValid?"stats-unavailable":
        account.stopped?account.reason:account.samples?"verifying-stall":account.reason;
    d->setProperty("Ath9kFrontendRXBSDAccounting",state);
    d->setProperty("Ath9kFrontendRXBSDPendingPackets",UInt64(0),64);
    d->setProperty("Ath9kFrontendRXBSDPendingBytes",UInt64(0),64);
    d->setProperty("Ath9kFrontendRXBSDStatsValid",d->_rxBSDStatsValid);
    d->setProperty("Ath9kFrontendRXDelivery",account.forwardOnly?"public-ifnet-input-single-owner":
        d->_immediateRX?"ionetwork-interface-immediate":
        d->_nativeRX?"ionetwork-interface-queue":"public-ifnet-input-explicit-deltas");
#undef FRONTEND_NUMBER
}
void Ath9kEthernetController::link(void *ctx,bool up){
    auto *d=static_cast<Ath9kEthernetController *>(ctx);d->_link=up;if(!up)flush(ctx);
    // Nominal legacy capability, not a measurement of current Wi-Fi goodput.
    d->setLinkStatus(kIONetworkLinkValid|(up?kIONetworkLinkActive:0),d->_medium,up?(d->_owner?d->_owner->networkNominalBitsPerSecond():kHT20NominalBitsPerSecond):0);
    if(up&&d->_enabled)d->startOutputQueue();
    else d->stopOutputQueue();
}
void Ath9kEthernetController::writable(void *ctx){
    auto *d=static_cast<Ath9kEthernetController *>(ctx);
    if(d->_queue&&d->_enabled&&d->_link&&!d->_outputStopPending)d->_queue->service();
}
void Ath9kEthernetController::stopOutputQueue(){
    if(!_queue)return;
    if(_inOutputPacket){
        // IOBasicOutputQueue::stop waits for the dequeue callback to
        // return. A radio failure can call link(false) from that callback.
        _outputStopPending=true;
        if(_outputTimer){
            _outputTimer->enable();
            if(_outputTimer->setTimeoutMS(1)!=kIOReturnSuccess)
                IOLog("Ath9kMac: Ethernet output queue stop timer failed\n");
        }
        return;
    }
    _queue->stop();
    _queue->flush();
    _outputStopPending=false;
}
void Ath9kEthernetController::startOutputQueue(){
    if(!_queue||!_enabled||!_link)return;
    if(_outputStopPending){
        if(_inOutputPacket)return;
        stopOutputQueue();
    }
    _queue->start();
    if(_queue&&_enabled&&_link&&!_outputStopPending)_queue->service();
}
void Ath9kEthernetController::outputTimerFired(OSObject *owner,IOTimerEventSource *source){
    auto *d=static_cast<Ath9kEthernetController *>(owner);
    if(source!=d->_outputTimer||!d->_outputStopPending)return;
    d->stopOutputQueue();
    d->startOutputQueue();
}
IOReturn Ath9kEthernetController::removeOutputTimerAction(OSObject *owner,void *,void *,void *,void *){
    auto *d=static_cast<Ath9kEthernetController *>(owner);
    auto *timer=d->_outputTimer;
    if(timer){
        d->_outputTimer=nullptr;
        timer->cancelTimeout();
        timer->disable();
        d->getWorkLoop()->removeEventSource(timer);
        timer->release();
    }
    return kIOReturnSuccess;
}
IOReturn Ath9kEthernetController::selectMedium(const IONetworkMedium *m){
    if(m!=_medium)return kIOReturnUnsupported;
    setCurrentMedium(m);return kIOReturnSuccess;
}
IOReturn Ath9kEthernetController::setPromiscuousMode(bool on){return on?kIOReturnUnsupported:kIOReturnSuccess;}
IOReturn Ath9kEthernetController::setMulticastMode(bool){return kIOReturnSuccess;}
IOReturn Ath9kEthernetController::setMulticastList(IOEthernetAddress *,UInt32){return kIOReturnSuccess;}
const OSString *Ath9kEthernetController::newVendorString()const{return OSString::withCString("Qualcomm Atheros");}
const OSString *Ath9kEthernetController::newModelString()const{return OSString::withCString(kAdapterDisplayName);}
bool Ath9kPCIDevice::createNetworkInterface(){
    if(_networkController)return true;
    uint8_t mac[6];if(!networkMAC(mac)||!_iqWorkLoop)return false;
    auto *n=new Ath9kEthernetController;
    if(!n)return false;
    n->bind(this);
    if(!n->init(nullptr)||!n->attach(this)){n->release();return false;}
    if(!n->start(this)){n->detach(this);n->release();return false;}
    _networkController=n;setProperty("Ath9kNetworkInterfaceRegistered",true);return true;
}
void Ath9kPCIDevice::releaseNetworkInterface(){
    if(!_networkController)return;
    _networkController->stop(this);_networkController->detach(this);_networkController->release();_networkController=nullptr;
}
