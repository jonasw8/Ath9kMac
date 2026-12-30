#pragma once
#include <IOKit/network/IOEthernetController.h>
#include <IOKit/network/IOEthernetInterface.h>
#include <IOKit/network/IOGatedOutputQueue.h>
#include <IOKit/network/IONetworkStats.h>
#include "Ath9kPCIDevice.hpp"
#include <net/kpi_interface.h>
class Ath9kEthernetController:public IOEthernetController {
    OSDeclareDefaultStructors(Ath9kEthernetController)
private:
    Ath9kPCIDevice *_owner=nullptr;
    IOWorkLoop *_sharedWorkLoop=nullptr;
    IONetworkInterface *_interface=nullptr;
    IOOutputQueue *_queue=nullptr;
    IOTimerEventSource *_outputTimer=nullptr;
    const IONetworkMedium *_medium=nullptr;
    bool _enabled=false,_link=false,_nativeRX=true,_flushingRX=false;
    bool _immediateRX=false;
    bool _inOutputPacket=false,_outputStopPending=false;
    IONetworkStats *_stats=nullptr;
    uint8_t _packet[1514]={};
    uint64_t _rxOffered=0,_rxQueued=0,_rxSubmitted=0,_rxSubmittedBytes=0;
    uint64_t _rxStateDrops=0,_rxAllocationErrors=0,_rxCopyErrors=0,_rxFlushes=0,_rxQueueMismatch=0;
    uint32_t _rxPending=0;uint64_t _rxPendingBytes=0;
    mbuf_t _rxHead=nullptr,_rxTail=nullptr; ifnet_t _rxIfnet=nullptr;
    uint64_t _rxNativeFlushed=0,_rxNativeUnconfirmed=0,_rxNativeImmediate=0,_rxQueueFullDrops=0;
    uint64_t _rxBSDSamples=0;
    // Workloop-owned, tied to the same ifnet for the entire observation.
    struct BSDAccounting {
        uint32_t index=0,samples=0;
        uint64_t accepted=0,sinceMs=0;
        bool stopped=false,forwardOnly=false;
        const char *reason="observing";
        void stop(const char *why){stopped=true;samples=0;forwardOnly=false;reason=why;}
    } _rxAccounting;
    bool _manualBatch=false;
    uint64_t _rxBSDCorrections=0,_rxBSDCorrectedPackets=0,_rxBSDCorrectedBytes=0,_rxBSDCorrectionFailures=0;
    bool _repairRXStats=true;
    void checkRXAccounting(ifnet_t,struct ifnet_stats_param &);
    uint64_t _rxInputErrors=0,_rxRejected=0,_rxHeaderErrors=0,_rxInterfaceErrors=0;
    uint64_t _rxBSDPackets=0,_rxBSDBytes=0,_rxBSDTXPackets=0,_rxBSDDropped=0,_rxBSDNoProtocol=0;uint32_t _rxBSDIfIndex=0;int _rxLastInputError=0;bool _rxBSDStatsValid=false;
    static bool receive(void *,const uint8_t *,size_t);
    static void flush(void *);
    static void publish(void *);
    static IOReturn drainInputAction(OSObject *,void *,void *,void *,void *);
    static IOReturn removeOutputTimerAction(OSObject *,void *,void *,void *,void *);
    static void outputTimerFired(OSObject *,IOTimerEventSource *);
    void stopOutputQueue();
    void startOutputQueue();
    static void link(void *,bool);
    static void writable(void *);
public:
    void bind(Ath9kPCIDevice *owner){_owner=owner;_sharedWorkLoop=owner?owner->networkWorkLoop():nullptr;
        if(_sharedWorkLoop)_sharedWorkLoop->retain();}
    bool start(IOService *)override;
    bool configureInterface(IONetworkInterface *)override;
    void stop(IOService *)override;
    void free()override;
    IOWorkLoop *getWorkLoop()const override;
    IOOutputQueue *createOutputQueue()override;
    UInt32 outputPacket(mbuf_t,void *)override;
    IOReturn getHardwareAddress(IOEthernetAddress *)override;
    IOReturn enable(IONetworkInterface *)override;
    IOReturn disable(IONetworkInterface *)override;
    IOReturn selectMedium(const IONetworkMedium *)override;
    IOReturn setPromiscuousMode(bool)override;
    IOReturn setMulticastMode(bool)override;
    IOReturn setMulticastList(IOEthernetAddress *,UInt32)override;
    const OSString *newVendorString()const override;
    const OSString *newModelString()const override;
};
