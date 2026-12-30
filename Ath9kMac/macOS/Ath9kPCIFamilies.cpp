#include "Ath9kPCIDevice.hpp"
#include "Ath9kKernelMMIO.hpp"
#include "Ath9kRuntime.hpp"
#include "Ath9kSecuritySession.hpp"
#include "Ath9kAdvancedState.hpp"
#include "../Core/Version.hpp"
#include "../Hardware/LinuxHAL/StationHAL.h"
#include "../Hardware/LinuxHAL/OEMProfiles.h"
#include "../Hardware/80211/Station.hpp"
#include "../Hardware/80211/PowerSave.hpp"
#include "../Hardware/80211/DynAck.hpp"
#include "../Hardware/80211/FamilyRadioHealth.hpp"
#include "../Hardware/80211/Spectral.hpp"
#include "../Hardware/80211/RXData.hpp"
#include "../Hardware/80211/RadioDiscovery.hpp"
#include "../Hardware/80211/DFSClient.hpp"
#include "../Hardware/80211/ActiveScan.hpp"
#include "../Hardware/80211/HTRateControl.hpp"
#include "../Hardware/80211/HTCoexistence.hpp"
#include "../Hardware/80211/BlockAck.hpp"
#include "../Hardware/80211/TXAMSDU.hpp"
#include "../Hardware/80211/RXReorder.hpp"
#include "../Hardware/Regulatory/RegulatoryPolicy.hpp"
#include "../Hardware/Families/AR9002/AR9287Regulatory.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOFilterInterruptEventSource.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOMapper.h>
#include <IOKit/IOTimerEventSource.h>
#include <libkern/c++/OSBoolean.h>

namespace {
namespace Station=Ath9k::Station;
namespace FamilyPS=Ath9k::PowerSave;
namespace Discovery=Ath9k::RadioDiscovery;
namespace Regulatory=Ath9k::Regulatory;
namespace Legacy=Ath9k::LegacyTXPolicy;
constexpr uint32_t basicCapabilities=Ath9kCapRegulatoryPower|Ath9kCapScan|Ath9kCapConnect|Ath9kCapWPA2|Ath9kCapActiveScan|
    Ath9kCapCSA|Ath9kCapControlledRoam;
constexpr unsigned kLegacyRXSlots=128;
constexpr unsigned kTXAggregateLimit=32,kTXAggregateDepth=2;
constexpr unsigned kTXDescriptorsPerQueue=kTXAggregateDepth*kTXAggregateLimit;
constexpr unsigned kTXAggregateRetries=2;
constexpr unsigned kPendingLimit=kTXDescriptorsPerQueue+4; // reserve control and retry headroom
constexpr unsigned kRXSlots=256;
constexpr unsigned kRXBAWindow=64,kLegacyRXBAWindow=16;
constexpr size_t kDescriptorBytes=AthFamilyLegacyDescriptorBytes;
constexpr size_t kBufferBytes=AthFamilyBufferBytes;
constexpr size_t kRXDescriptors=kLegacyRXSlots*kDescriptorBytes;
constexpr size_t kTXDescriptor=kRXDescriptors;
constexpr unsigned kTXSlots=AthFamilyTxQueues*kTXDescriptorsPerQueue;
// Leave room for outstanding MPDUs to return to software after a partial BA.
constexpr unsigned kQueueSize=kPendingLimit+kTXSlots+1;
constexpr size_t kStatusRing=kTXDescriptor+kTXSlots*kDescriptorBytes;
constexpr size_t kTXBuffer=kStatusRing+kBufferBytes;
constexpr size_t kRXBuffers=kTXBuffer+kTXSlots*kBufferBytes;
constexpr size_t kMCIOffset=kRXBuffers+kRXSlots*kBufferBytes;
constexpr size_t kTotalBytes=kMCIOffset+kBufferBytes;
constexpr auto kNoSlot=~0U;
constexpr uint64_t kConnectMs=35000;
constexpr uint64_t kDwellMs=350;
constexpr uint64_t kInitialCalMs=32000;
// Include two full 30 s IQ windows after the RX/NF prerequisite.
// The association timer starts afresh only after the ACK gate opens.
static_assert(AthFamily9287InitialMaxMs<1000ULL*ATH9K_ADV_AUTH_PREPARATION_SECONDS,
              "external authenticator must wait for station calibration");
constexpr uint64_t kRuntimeRecoveryIntervalMs=60000;
constexpr uint64_t kTXStallMs=1500;
constexpr unsigned kTXStatusReadAttempts=3;
constexpr unsigned kLegacySnapshotAttempts=3;
constexpr uint64_t kLongCalibrationMs=30000,kCalibratedPollMs=1000,kInitialCalPollMs=20,kNFLoadTimeoutMs=500;
constexpr uint64_t kAR9485NFLoadTimeoutMs=2000;
constexpr uint64_t kNFMeasurementTimeoutMs=2000;
constexpr uint64_t kANIIntervalMs=250,kPeriodicCalibrationMs=20*60*1000;
constexpr uint64_t kBGDwellMs=110,kBGHomeGapMs=220,kBGHandshakeMs=500,kBGReturnMs=750;
constexpr uint64_t kCSAResumeMs=15000;
constexpr unsigned kNFLoadPollMs=5;
constexpr unsigned kIdlePollMs=20,kPendingTXPollMs=2,kTrafficPollMs=1;
constexpr unsigned kRXServiceBudget=32,kEDMARXServiceBudget=64;
constexpr uint64_t kEDMARXServiceUs=2000,kEDMARXHighServiceUs=500;
constexpr unsigned kRXContinuationUs=250;
constexpr uint64_t kTrafficPollHoldMs=100;
constexpr uint16_t kDataReason=3;
constexpr uint16_t kMichaelMICFailure=14;
constexpr uint64_t kTKIPWindowMs=60000;
constexpr uint16_t kManagementType=0x00fc;
static_assert(AthFamilyTxStatusCount*AthFamilyTxStatusBytes<=kBufferBytes,"TX status crosses its page");
static_assert(kStatusRing%kBufferBytes==0,"TX status must start on a new page");
static_assert(AthFamilyTxQueues*AthFamilyTxDepth<AthFamilyTxStatusCount,"EDMA TX status capacity");

const char *phaseName(Ath9kRadioPhase phase)
{
    switch(phase){
    case Ath9kIdle:return "idle";
    case Ath9kPreparing:return "preparing-radio";
    case Ath9kScanning:return "scanning";
    case Ath9kConnecting:return "connecting";
    case Ath9kConnected:return "connected";
    case Ath9kSleeping:return "sleeping";
    default:return "error";
    }
}

const char *irqFaultName(uint32_t flags)
{
    if(flags&AthFamilyIRQAccess)return "family-irq-mmio-unavailable";
    if(flags&AthFamilyIRQCompletionTimeout)return "family-pcie-completion-timeout";
    if(flags&AthFamilyIRQHostFatal)return "family-pci-host-fatal";
    if(flags&AthFamilyIRQParity)return "family-pci-parity";
    if(flags&AthFamilyIRQBaseband)return "family-baseband-watchdog";
    return "family-irq-fatal";
}


}

// This is the PCI owner for the additional families. Both paths share
// the existing public Ethernet frontend and serialized UserClient ABI.
class Ath9kFamilyStation {
#ifdef ATH9K_TEST_MULTIFAMILY_ADAPTER
    friend struct QueueEstimateTest;
#endif
    struct RXWindow {
        Ath9k::RXReorder::Slot entries[kRXBAWindow];
        static void *operator new(size_t n) noexcept{return IOMalloc(n);}
        static void operator delete(void *p) noexcept{if(p)IOFree(p,sizeof(RXWindow));}
    };
    struct RXWindowStorage {
        RXWindow *window=nullptr;
        Ath9k::RXReorder::Slot *slots=nullptr;
        RXWindowStorage()=default;
        RXWindowStorage(const RXWindowStorage &)=delete;
        RXWindowStorage &operator=(const RXWindowStorage &)=delete;
        bool prepare()
        {
            idleSince=0;
            if(!window)window=new RXWindow;
            slots=window?window->entries:nullptr;
            return slots!=nullptr;
        }
        uint64_t idleSince=0;
        void release(){
            if(window){
                AthSecurity::wipe(window,sizeof(*window));
                delete window;
            }
            slots=nullptr;window=nullptr;idleSince=0;
        }
        ~RXWindowStorage(){release();}
    };
    enum class Recovery:uint8_t { None, IRQ, Calibration, TX, DMA, Background, Health };
    enum class AggregateResult:uint8_t { None, Submitted, WaitForIdle, Error };
    enum class Visit:uint8_t { None, Home, Drain, SleepNotice, Away, Resume, WakeNotice };
    struct Background {
        Visit phase=Visit::None;
        uint64_t remaining=0;
        uint8_t home=0;
        uint64_t until=0;
        bool cancel=false,completion=false,ack=false,passiveFallback=false;
    } background;
    uint64_t backgroundProbes=0,backgroundFallbacks=0;
    struct RxQueue {
        unsigned first=0,count=0,cursor=0;
        bool discard=false;
        size_t continuationBytes=0;
        uint8_t continuation[kBufferBytes]={};
        void reset(unsigned f,unsigned n){first=f;count=n;cursor=0;discard=false;continuationBytes=0;}
        unsigned slot()const{return first+cursor;}
        void advance(){cursor=(cursor+1)%count;}
    };
    struct QueuedTX {
        uint8_t bytes[2048];
        uint16_t length=0;
        uint8_t retries=0,powerNotice=0;
        uint8_t externalKind=0;
        uint64_t externalCookie=0;
        bool management=false,authorize=false,eapol=false,leave=false,hardwareCCMP=false;
        bool needsCCMP=false,mergeable=false;
        uint16_t airBytes()const{return uint16_t(length+4+(needsCCMP?16:hardwareCCMP?8:0));}
    };
    struct ActiveTX {
        AthFamilyTXPlan descriptor={};
        Ath9k::LegacyRateControl::Plan ht;
        uint16_t length=0,sequence=0;
        uint8_t retries=0,members=1,tid=16,powerNotice=0,barTID=16;
        uint8_t externalKind=0;
        uint64_t externalCookie=0;
        bool control=false,authorize=false,leave=false;
    };
    struct TXQueue {
        ActiveTX slots[kTXDescriptorsPerQueue];
        unsigned capacity=kTXDescriptorsPerQueue,head=0,used=0,chains=0,aggregates=0;
        // Remains true if only the second BA of a linked pair is outstanding.
        bool linkedPair=false;
        uint64_t progressAt=0;
        unsigned index(unsigned offset)const{return (head+offset)%capacity;}
    };

    Ath9kPCIDevice &owner;
    AthFamilyHAL *hal=nullptr;
    AthFamilyBoard board={};
    bool shared9287=false,initial9287=false;
    AthFamilyIQRefresh refreshIQ={};
    bool wowOEM=false;
    bool refreshingIQ=false,retainedIQ=false;
    uint64_t iqRefreshRetries=0,iqRefreshRetained=0,iqRefreshUpdated=0,iqRefreshFaults=0;
    uint32_t refreshGeneration=0;
    AthFamily9287Calibration cal9287={};
    uint32_t cal9287Generation=0;
    mutable Ath9k::AR9287PowerControl::Plan plan9287;
    uint16_t image9287[Ath9k::AR9287EEPROM::kLayoutWords]={};
    bool txAMSDUSupported()const{return board.enhanced||shared9287;}
    IOMemoryMap *bar=nullptr;
    IOMapper *mapper=nullptr;
    IOBufferMemoryDescriptor *memory=nullptr;
    IODMACommand *dma=nullptr;
    IOTimerEventSource *timer=nullptr;
    IOInterruptEventSource *irq=nullptr;
    bool dmaPrepared=false,memoryPrepared=false,irqAttached=false,timerAttached=false;
    Ath9k::DynAck::State dyn;
    bool dynRequested=false,proactiveRoam=false;
    uint64_t dynRetryAt=0,dynIdleRestores=0,dynDeferrals=0;
    uint64_t nextRoamReview=0,proactiveRoams=0;
    Ath9k::RadioDiscovery::RoamGuard roamGuard;
    FamilyPS::State ps;
    uint64_t regulatoryNarrowings=0;
    bool psWindow=false,magicArmed=false,servicePeriod=false;
    uint64_t psRetryAt=0,powerDeferred=0,wowFallbacks=0,suspendCount=0,resumeCount=0;
    FamilyPS::ServicePolicy uapsdPolicy;
    bool uapsdData=false,resumePending=false;
    uint64_t uapsdFallbacks=0,napStarted=0,napTotal=0,napCount=0;
    uint64_t resumeAt=0,resumeLinkMs=0,resumeLinks=0,wakeUnknown=0;
    uint64_t wakePattern=0,wakeBeacon=0,wakeMagic=0;
    uint64_t uapsdRestarts=0;
    unsigned psLosses=0;
    uint64_t nextTrigger=0,eospDeadline=0,uapsdTriggers=0,uapsdEOSP=0,uapsdTimeouts=0;
    bool powerSupported()const{return owner.getProperty("Ath9kFamilyPowerSave")==kOSBooleanTrue;}
    bool running=false,armed=false,quarantined=false,servicing=false,irqEnabled=false;
    bool pollingFallback=false,lastIRQFaultPolling=false;
    bool irqDeliveryVerified=false,msi9485=false;
    uint64_t handledCallbacks=0,irqFallbacks=0,txSnapshot=0;
    bool intx=false,intxArmed=false;
    AthFamilyIRQLine irqLine={};
    bool lastIRQFaultIRQEnabled=false;
    bool scan=false,retune=false,configured=false,authorizedLink=false,calibrated=false,acking=false,leaving=false;
    bool publishedLink=false,roamHolding=false;
    bool scanTX=false,forceHT20=false;
    bool csaPending=false,csaQuiet=false,csaAnnounced=false,csaMoved=false;
    uint64_t csaCancelled=0,localRetunes=0,actionSwitches=0;
    bool csaResuming=false,csaBeaconSeen=false;
    bool txControlActive=false,txLeaving=false,edcaCurrent=false;
    uint32_t rxAddress[kRXSlots]={},descAddress[kLegacyRXSlots]={};
    uint32_t mappedSpans[kRXSlots+kLegacyRXSlots+2*kTXSlots+2]={}; // off the kernel stack
    uint32_t txAddress[kTXSlots]={},txBufferAddress[kTXSlots]={},statusAddress=0;
    RxQueue rxLow,rxHigh;
    unsigned hold=kNoSlot,tail=kLegacyRXSlots-1,txStatusIndex=0;
    QueuedTX pending[kQueueSize]={};
    uint16_t txOrder[kQueueSize]={};
    TXQueue txQueues[AthFamilyTxQueues];
    AthFamilyEDCA edca[AthFamilyTxQueues]={};
    unsigned nextLegacyAC=0;
    bool peerRatesChanged=false;
    unsigned txHead=0,txCount=0,txInFlight=0,txPeak=0;
    unsigned txAggregatesInFlight=0,txAggregatePeak=0,txLargestAggregate=0,rxDrainPeak=0;
    unsigned ar9485AggregateDepth=1,configuredAggregateDepth=0;
    // Device lifetime limits survive clearSoftware(). Never re-submit a
    // descriptor or a CCMP packet from the generation that stalled.
    bool adaptiveLegacy=false,legacySingleBatch=false;
    uint32_t legacyFallbackGeneration=0;
    bool tx9287NoAMPDU=false,tx9287NoSTBC=false;
    bool txExtraUsed=false;
    uint32_t txRecoveredGeneration=0;
    uint64_t txExtraRecoveries=0;
    struct LegacyTXStall {
        uint32_t generation=0,queue=0,members=0,ageMs=0,backlog=0,rate=0;
        uint32_t pending=0,chains=0;
        bool linked=false,finalDone=false;
        bool enabled=false,valid=false,done=false,control=false,stbc=false;
        const char *position="unknown";
    } lastTXStall;
    uint64_t legacyDoubleBatches=0;
    unsigned maxAggregateMembers=0;
    uint32_t txAverageAggregateBytes=0;
    uint64_t txACCompleted[AthFamilyTxQueues]={};
    uint64_t txAggregates=0,txAggregateMPDUs=0,txPartialBA=0,txAggregateRetries=0,txAggregateDrops=0;
    uint64_t txAMSDUs=0,txAMSDUMSDUs=0;
    uint64_t txWrongBATID=0,txBARs=0,txBARFailures=0;
    uint64_t txBAHealthChecks=0,txBAHealthAfter=0;
    unsigned missingBAStreak=0;
    uint64_t batchTID[8]={},lostTID[8]={};
    uint64_t surveyCycles=0,surveyBusy=0,surveyRX=0,surveyTX=0,surveyRejected=0;
    uint64_t txBatchRounds[3]={},txUnconfirmedRounds[3]={},txBatchSize[4]={};
    uint64_t txBatchRadioLosses=0,txAttemptClamps=0,txGrouped=0;
    uint64_t txHTCompletions[3]={},txFinalSTBC=0,txFinalSGI=0,txFinalWide=0;
    uint64_t txBatchReductions=0,txBatchIncreases=0,txRetryLimitDrops=0;
    uint64_t txRetryQueueDrops=0,txRetrySessionDrops=0;
    uint64_t txAggregateLimitHits=0,txRetryAggregateMPDUs=0,txAggregateDepthFallbacks=0;
    uint64_t txSparseBA=0,txLegacyRefills=0,txEarlyRefills=0,txIdleWithBacklogEvents=0,txIdleWithBacklogTotalUs=0,txIdleWithBacklogMaxUs=0;
    uint64_t txFlowBypasses=0;
    uint64_t airtimeUs[4]={},airtimeFinish[4]={};
    void chargeAirtime(uint8_t ac,const ActiveTX &active,const AthFamilyTX &feedback){
        if(active.control||feedback.finalSeries>=4)return;
        const auto &d=active.descriptor;
        uint64_t us=0;
        for(unsigned i=0;i<=feedback.finalSeries;++i){
            unsigned attempts=i==feedback.finalSeries?1U+feedback.retries:d.tries[i];
            if(attempts>d.tries[i]){attempts=d.tries[i];++txAttemptClamps;}
            us+=uint64_t(d.duration[i]+50U)*attempts;
        }
        // Virtual finish times in weighted microseconds, including retries.
        constexpr unsigned cost[4]={4,8,2,1};
        airtimeUs[ac]+=us;
        airtimeFinish[ac]+=us*cost[ac];
        // Bound catch-up for a newly active class to one short burst.
        for(auto &v:airtimeFinish)if(v+32000U<airtimeFinish[ac])v=airtimeFinish[ac]-32000U;
    }
    uint64_t txIdleWithBacklogStartedUs=0;
    uint64_t hwKeyInstalls=0,hwKeyFailures=0,hwCCMPFrames=0;
    uint64_t txSoftwareCCMPCalls=0,txSoftwareCCMPUs=0,txHardwareCCMPPrepareCalls=0,txHardwareCCMPPrepareUs=0;
    uint64_t rxSoftwareCCMPCalls=0,rxSoftwareCCMPUs=0;
    uint64_t hwRXEpoch=0,hwRXFrames=0,hwRXRejected=0,hwRXTransactions=0;
    uint8_t hwKey[16]={};
    uint8_t hwRXMask=0,hwRXKeys[5][16]={};
    bool hwKeyInstalled=false,hwKeyFallback=false,boardHardwareTX=false,boardHardwareRX=false;
    uint16_t programmedAid=0;
    uint64_t scanRemaining=0,rxMask=0,txMask=0,scanRequestedMask=0,scanCompletedMask=0;
    uint8_t channel=1;
    uint8_t csaChannel=0,csaPower=255;
    bool joinPowerRetried=false,firstTXPowerChecked=false;
    uint32_t stationPowerGeneration=0;
    int8_t secondary=0;
    char country[3]={'0','0',0},error[96]={};
    uint32_t serial=0,scanSerial=0,failureRegister=0;
    uint32_t csaCount=0,roamCount=0;
    uint64_t csaDeadline=0,csaResumeDeadline=0,nextRoamAt=0,roamHoldDeadline=0;
    uint64_t csaPreserved=0,csaTXDrops=0;
    uint64_t resumeMoves=0,preservedResumes=0,preservedSequences=0;
    uint16_t csaResetTXBA=0;
    uint64_t stageAt=0,operationDeadline=0,calibrationDeadline=0,nextCal=0,nextNF=0,leaveDeadline=0;
    uint64_t timerDueUs=0,trafficPollUntil=0,trafficPollArms=0;
    uint64_t pollLatency[5]={},stbcFrames=0,ldpcFrames=0;
    uint64_t pollLatenessMaxUs=0,rxBudgetHits=0,rxContinuationArms=0;
    uint64_t associationSerial=0,probeSkips=0;
    uint64_t rxTimeBudgetHits=0,rxServicePasses=0,rxServiceTotalUs=0,rxServiceMaxUs=0;
    unsigned rxReorderCursor=0,rxReorderReleasePeak=0;
    bool rxContinuationPending=false;
    uint64_t lastIRQAt=0,irqSnapshot=0,rxSnapshot=0;
    uint64_t irqCalls=0,rxDescriptors=0,rxDrops=0,txDone=0,txErrors=0,beacons=0;
    uint64_t ethernetRX=0,ethernetRXBytes=0,ethernetTX=0,ethernetTXBytes=0;
    int surveyMode=AthSurveyOff;
    uint64_t spectralRuns=0,spectralSamples=0,spectralRejected=0,radarDwells=0,radarPulses=0;
    uint8_t spectralChannel=0,radarChannel=0,radarWidth=0;
    Ath9k::Spectral::Detector radarDetector;
    Ath9k::DFSClient::Observation observation;
    bool observeScan=false;
    Ath9k::Spectral::Spectrum spectrum;
    uint64_t radarTrains=0;
    uint8_t radarTrainRegion=0,radarTrainType=0,radarTrainChannel=0,spectrumChannel=0;
    bool streamingFFT=false;
    Ath9k::Spectral::Peak spectralPeak;
    Ath9k::Spectral::WidePeak widePeak;
    uint64_t spectralWide=0;
    uint64_t rxCRC=0,rxPHY=0,rxDecrypt=0,rxMIC=0,rxDMAInvalid=0,rxDMAAssembled=0,rxDeliveryDrops=0,rxCryptoDrops=0;
    uint64_t txContradictoryBA=0,txMissingBA=0;
    uint64_t txNoACKs=0,txUnderruns=0,txFiltered=0,txTransportErrors=0,txTimeouts=0,txRecoveryAttempts=0,txRecoveries=0;
    uint64_t dmaRecoveryAttempts=0,dmaRecoveries=0;
    uint64_t txStatusReadRetries=0,txStatusInvalidRecords=0;
    uint64_t rxStatusReadRetries=0,rxStatusInvalidRecords=0,rxLostDone=0;
    uint64_t rxStatusRecovered=0,rxStatusDeferred=0,txStatusRecovered=0,txStatusDeferred=0,txStatusBusy=0;
    const char *dmaServiceFailure=nullptr;
    uint64_t htTXFrames=0,legacyDataTXFrames=0,ctsTXFrames=0;
    uint64_t irqGTT=0,irqCST=0,gttChecks=0;
    unsigned consecutiveGTT=0;
    uint64_t irqRXOverruns=0,irqRXEOL=0,irqTXTimeouts=0;
    uint64_t irqReadRetries=0,irqFaults=0,irqRecoveryAttempts=0,irqRecoveries=0;
    Ath9k::FamilyRadioHealth health;
    uint64_t healthChecks=0,macHangs=0,rxInactive=0,healthRecoveryAttempts=0,healthRecoveries=0;
    const char *lastHealthFault="none";
    Recovery reconnecting=Recovery::None;
    uint64_t retryDue=0,delayedAttempts=0;
    uint32_t retryGeneration=0;
    unsigned delayStep=0;
    bool legacyReadShort=false;
    uint64_t nextRuntimeRecovery=0,calibrationRecoveryAttempts=0,calibrationRecoveries=0;
    uint64_t nfLoadDeadline=0,nfLoadStarts=0,nfLoadCompletions=0,nfLoadTimeouts=0;
    uint64_t nfMeasurementDeadline=0,nfMeasurementTimeouts=0;
    uint64_t nfLoadStartedMs=0,nfLoadDeferrals=0,nfLoadLateCompletions=0;
    uint64_t nfLastLoadDurationMs=0,nfLastTimeoutUptimeMs=0,nfLastTimeoutDurationMs=0;
    uint64_t calibrationRecoveryStartedMs=0,calibrationLastRecoveryDurationMs=0;
    uint64_t nextANI=0,nextPeriodicCal=0,periodicCalDeadline=0,aniSamples=0,periodicCalRuns=0;
    AthFamilyANI ani={};
    uint32_t nfLastAGC=0,nfLastTimeoutAGC=0,nfLastTimeoutGeneration=0,calibrationErrno=0;
    const char *nfState="idle",*nfLastFailure="none";
    AthFamilyIRQ lastIRQFault={};
    const char *lastIRQFaultReason="none";
    uint32_t lastIRQFaultRegister=0;
    uint64_t tkipGroupRX=0,tkipMICFailures=0,lastTKIPMICFailure=0,tkipBlockedUntil=0;
    Ath9kRadioPhase phase=Ath9kIdle;
    Ath9kControlRequest profile={};
    Discovery::Cache cache;
    Ath9k::DFSClient::Guard dfs;
    bool dfsEnabled()const{return board.band5GHz&&owner.getProperty("Ath9kDFSClient")==kOSBooleanTrue;}
    bool stopDFS(uint64_t t){
        if(!dfs.expired(t))return false;
        const char *reason=dfs.stopReason?dfs.stopReason:"family-dfs-beacon-lost";
        if(!dfs.stopReason)++dfs.stops;
        cache.clear();
        const bool quiet=ath_family_tx_quiet(hal);
        fail(quiet?reason:"family-dfs-stop-unverified",!quiet);
        return true;
    }
    uint64_t missingChannel=0,adjacentChannel=0;
    Ath9k::HTCoexistence::State coexistence;
    uint64_t coexistenceReports=0,coexistenceScans=0,coexistenceFallbacks=0;
    Ath9k::ActiveScan::State scanProbe;
    uint64_t scanProbeSubmissions=0;
    uint64_t backgroundVisits=0,backgroundCompletions=0,backgroundFailures=0;
    uint64_t backgroundFastChanges=0,backgroundFastFallbacks=0;
    Ath9k::HTRateControl::State htRates;
    Ath9k::HTRateControl::Delivery delivery;
    Ath9k::HTRateControl::Load radioLoad;
    uint64_t powerReductions=0,loadTransitions=0;
    unsigned stationPower=0,requestedStationPower=0;
    uint8_t powerSources=0;
    uint64_t powerRestorations=0;
    uint64_t joinPowerRetries=0;
    uint64_t txCompleteBA=0,txEmptyBA=0,txNoValidBA=0,txAggregateTransport=0;
    unsigned txBudget(unsigned round,uint64_t t)const{
        AthFamilyRadioStats rf={};
        if(hal&&channel<=Ath9kChannels2GHz)ath_family_radio_stats(hal,&rf);
        const auto budget=radioLoad.budget(round,(rf.mciActive&&rf.btPriority)||rf.wirePriority,t);
        return ((rf.mciActive&&rf.btRealtime)||rf.wireScanning)&&budget>2400?2400:budget;
    }
    uint32_t linkRXRateKbps=0,linkTXRateKbps=0;
    int32_t peerRSSI=-127;
    Ath9k::BlockAck::State blockAck;
    Ath9k::RXReorder::WindowedState<kRXBAWindow,RXWindowStorage> reorder;
    uint16_t rxBATIDs=0,pendingTXDelete=0,pendingRXDelete=0;
    bool rxDeliveryFailed=false;
    uint64_t rxBAAgreements=0,rxAgedBA=0,rxAMPDUs=0,rxAMPDUSubframes=0;
    Station::State station;
    Ath9kSecuritySession *security=nullptr;
    Ath9kAdvancedState *external=nullptr;
    uint32_t nextExternalToken=0;
    enum { ExternalAuth=1, ExternalM4=2 };
    Ath9k::RXData::Fragments fragments;
    alignas(4) uint8_t snapshot[kDescriptorBytes]={},rfFrame[kBufferBytes]={};
    uint8_t ethernet[1514]={},frame[2048]={};
    uint8_t amsduFrame[kBufferBytes]={};

    uint32_t capabilities()const;
    void externalSnapshot(Ath9kAdvancedReply &)const;
    void externalEvent(unsigned,const uint8_t * = nullptr,size_t = 0,int = 0,uint32_t = 0,uint64_t = 0);
    void externalScanDone(Ath9kScanResult);
    void externalClose(uint16_t,const char *,const uint8_t * = nullptr,size_t = 0);
    bool serviceExternal(uint64_t);
    bool externalManagement(const uint8_t *,size_t,uint64_t,const Ath9k::RXReorder::CryptoTag &);
    bool externalTXComplete(uint8_t,unsigned,const ActiveTX &,bool);
    bool externalReadyForData()const;

    static bool mmioRead(void *context,uint32_t offset,uint32_t *value)
    {
        auto &s=*static_cast<Ath9kFamilyStation *>(context);
        return s.accessible()&&Ath9k::Ath9kKernelMMIO::read32(s.bar,offset,value);
    }
    static bool mmioWrite(void *context,uint32_t offset,uint32_t value)
    {
        auto &s=*static_cast<Ath9kFamilyStation *>(context);
        return s.accessible()&&Ath9k::Ath9kKernelMMIO::write32(s.bar,offset,value);
    }
    bool accessible()const
    {
        const auto command=owner._pci?owner._pci->configRead16(kIOPCIConfigCommand):0xffffU;
        return bar&&owner._devicePowerOn&&command!=0xffffU&&(command&2U);
    }
    static bool memoryOnly(void *context)
    {
        auto &s=*static_cast<Ath9kFamilyStation *>(context);
        return s.accessible()&&(s.owner._pci->configRead16(kIOPCIConfigCommand)&6U)==2U;
    }
    bool busMaster(bool on)
    {
        if(!owner._pci)return false;
        owner._pci->setBusMasterEnable(on);
        const auto command=owner._pci->configRead16(kIOPCIConfigCommand);
        const bool verified=command!=0xffffU&&bool(command&4U)==on&&(!on||(command&2U));
        owner.setProperty("Ath9kDMABusMasterEnabled",command!=0xffffU&&(command&4U)!=0);
        return verified;
    }
    uint64_t now()const{return Ath9kPCIDevice::integratedNowMs(&owner);}
    bool usesTrafficPolling()const
    {
        return (board.ar9485&&(!irqEnabled||!irqDeliveryVerified))||(board.ar9565&&!irqEnabled);
    }
    static void onTimer(OSObject *o,IOTimerEventSource *source)
    {
        auto *d=static_cast<Ath9kPCIDevice *>(o);auto *s=d->_familyStation;
        if(s&&s->timer==source&&s->timerDueUs&&!d->_serviceStopping){
            if(s->usesTrafficPolling()&&s->authorizedLink){
                const auto observed=workClockUs();
                const uint64_t us=observed>s->timerDueUs?observed-s->timerDueUs:0;
                if(us>s->pollLatenessMaxUs)s->pollLatenessMaxUs=us;
                ++s->pollLatency[us<100?0:us<1000?1:us<10000?2:us<100000?3:4];
            }
            s->timerDueUs=0;
            s->tick();
        }
    }
    static void onIRQ(OSObject *o,IOInterruptEventSource *source,int)
    {
        auto *d=static_cast<Ath9kPCIDevice *>(o);auto *s=d->_familyStation;
        if(!s||s->irq!=source||!s->running||!s->irqEnabled||d->_serviceStopping)return;
        ++s->irqCalls;
        if(!s->wakeForService()){s->fail("family-power-wake");return;}
        if(!s->serviceIRQ(true))return;
        if(!s->service())s->serviceFailed("family-dma-service");
        else s->scheduleRXContinuation();
    }
    static bool filterINTx(OSObject *o,IOFilterInterruptEventSource *source)
    {
        auto *s=static_cast<Ath9kPCIDevice *>(o)->_familyStation;
        if(!s||s->irq!=source||!__atomic_load_n(&s->intxArmed,__ATOMIC_ACQUIRE))return false;
        // Primary interrupt context: read causes only. PCI config access,
        // acknowledgements, fault accounting and DMA stay on the workloop.
        uint32_t async=0,sync=0;
        return Ath9k::Ath9kKernelMMIO::read32(s->bar,s->irqLine.asyncCause,&async)&&
            Ath9k::Ath9kKernelMMIO::read32(s->bar,s->irqLine.syncCause,&sync)&&
            !Ath9k::AR9002RXPreflight::suspicious(async)&&!Ath9k::AR9002RXPreflight::suspicious(sync)&&
            ((async&s->irqLine.asyncMask)||(sync&s->irqLine.syncMask));
    }
    void disableIRQ()
    {
        __atomic_store_n(&intxArmed,false,__ATOMIC_RELEASE);
        if(irq)irq->disable();
        irqEnabled=false;
    }
    bool fallbackToPolling(const char *mode)
    {
        disableIRQ();
        if(!ath_family_irq_polling(hal))return false;
        if(!pollingFallback)++irqFallbacks;
        pollingFallback=true;
        irqDeliveryVerified=false;
        owner.setProperty("Ath9kFamilyIRQMode",mode);
        return true;
    }
    bool serviceIRQ(bool fromIRQ)
    {
        const auto sample=ath_family_irq_service(hal);
        irqReadRetries=sample.retriedReads;
        const auto status=sample.flags;
        if(status&AthFamilyIRQRXOverrun)++irqRXOverruns;
        if(status&AthFamilyIRQRXEOL)++irqRXEOL;
        if(status&AthFamilyIRQTXTimeout)++irqTXTimeouts;
        if(status&AthFamilyIRQCST)++irqCST;
        if(status&AthFamilyIRQGTT)++irqGTT;
        if(status&AthFamilyIRQBaseband){
            ++bbWatchdogs;lastBBStatus=sample.watchdog;
            if(status&AthFamilyIRQFatal)lastHealthFault="family-baseband-watchdog";
            else ++bbPassive;
        }
        if(!(status&AthFamilyIRQFatal)){
            if((status&AthFamilyIRQGTT)&&++consecutiveGTT>=5){
                consecutiveGTT=0;++gttChecks;
                const int alive=ath_family_check_alive(hal);
                if(alive<0){fail("family-gtt-mmio",true);return false;}
                if(!alive){
                    ++macHangs;lastHealthFault="family-gtt-mac-hang";
                    recoverRuntime(Recovery::Health,lastHealthFault);
                    return false;
                }
            }
            if(fromIRQ&&(status&AthFamilyIRQHandled)){
                ++handledCallbacks;irqDeliveryVerified=true;
            }
            return true;
        }
        ++irqFaults;
        lastIRQFault=sample;
        lastIRQFaultPolling=!fromIRQ;
        lastIRQFaultIRQEnabled=irqEnabled;
        lastIRQFaultRegister=ath_family_last_failed_register(hal);
        lastIRQFaultReason=irqFaultName(status);
        // Never re-arm the suspect route on a recovery. A fatal error
        // still requires the ordinary verified DMA stop and cold reset.
        if(board.ar9485&&irqEnabled){
            disableIRQ();irqDeliveryVerified=false;pollingFallback=true;++irqFallbacks;
            owner.setProperty("Ath9kFamilyIRQMode","polling-after-irq-fault");
        }
        if(status&AthFamilyIRQAccess)fail(lastIRQFaultReason);
        else recoverRuntime(Recovery::IRQ,lastIRQFaultReason);
        return false;
    }
    bool delayUs(unsigned us)
    {
        if(running&&hal){
            const auto deadline=ath_family_coexist_delay(hal,now());
            if(deadline&&us>deadline*1000U)us=deadline*1000U;
        }
        if(csaPending){
            const auto stamp=now();
            const auto left=csaDeadline>stamp?csaDeadline-stamp:0;
            if(left<=us/1000U)us=left?unsigned(left)*1000U:1U;
        }
        const auto due=workClockUs()+us;
        timer->enable();
        const auto result=us%1000U?timer->setTimeoutUS(us):timer->setTimeoutMS(us/1000U);
        if(result==kIOReturnSuccess){
            timerDueUs=due;
            if(usesTrafficPolling()&&authorizedLink&&us==kTrafficPollMs*1000U)++trafficPollArms;
            return true;
        }
        fail("family-timer-scheduling");
        return false;
    }
    bool delay(unsigned ms){return delayUs(ms*1000U);}
    void cancelTimer()
    {
        timerDueUs=retryDue=0;
        if(timer){timer->cancelTimeout();timer->disable();}
    }
    unsigned pollInterval(uint64_t t)const
    {
        if(!board.enhanced&&background.phase==Visit::Resume&&!calibrated)return 3;
        const bool pending=txInFlight||txCount;
        if(usesTrafficPolling()&&authorizedLink&&(pending||t<trafficPollUntil))return kTrafficPollMs;
        if(pending)return kPendingTXPollMs;
        if(nfLoadDeadline)return kNFLoadPollMs;
        if(authorizedLink&&running&&irqEnabled&&irqDeliveryVerified&&ps.enabled&&
           ps.phase==FamilyPS::Phase::Awake&&!ps.exitNeeded&&!servicePeriod&&
           !rxContinuationPending&&!rxBATIDs&&!rxLow.continuationBytes&&!rxHigh.continuationBytes&&
           !psWindow&&!ps.beacon.unicast&&!ps.beacon.multicast&&!dfs.home&&!leaving&&!retune&&!scan&&
           !csaPending&&!csaResuming&&!periodicCalDeadline&&!nfMeasurementDeadline&&
           background.phase==Visit::None&&(!security||!security->pairRekey)&&
           t>=ps.lastActivity&&t-ps.lastActivity>=1000&&t>=station.lastBeacon&&
           t-station.lastBeacon<150&&nextANI>t&&nextANI-t>=40&&nextNF>t&&nextNF-t>=40&&
           nextPeriodicCal>t&&nextPeriodicCal-t>=40)return 40;
        return kIdlePollMs;
    }
    void scheduleRXContinuation()
    {
        if(!running||!authorizedLink||!rxContinuationPending)return;
        if(timerDueUs&&timerDueUs<=workClockUs()+kRXContinuationUs)return;
        if(delayUs(kRXContinuationUs))++rxContinuationArms;
    }
    void measureIdleTXBacklog(bool waiting)
    {
        if(waiting&&!txIdleWithBacklogStartedUs){
            txIdleWithBacklogStartedUs=workClockUs();
            ++txIdleWithBacklogEvents;
        }else if(!waiting&&txIdleWithBacklogStartedUs){
            const auto elapsed=workClockUs()-txIdleWithBacklogStartedUs;
            txIdleWithBacklogTotalUs+=elapsed;
            if(elapsed>txIdleWithBacklogMaxUs)txIdleWithBacklogMaxUs=elapsed;
            txIdleWithBacklogStartedUs=0;
        }
    }
#include "Ath9kFamilyDiagnostics.inl"
    void publish()
    {
        publishDiagnostics();
        if(board.ar9565)owner.setProperty("Ath9kAR9565RXIQStatus",ath_family_ar9565_rx_iq_status(hal));
        owner.setProperty("Ath9kControlPhase",phaseName(phase));
        owner.setProperty("Ath9kControlLastError",error);
        owner.setProperty("Ath9kDiagnosticResetGeneration",owner._resetGeneration,32);
        owner.setProperty("Ath9kFamilyChannel",channel,8);
        owner.setProperty("Ath9kFamilyChannelSwitches",csaCount,32);
        owner.setProperty("Ath9kFamilyChannelSwitchCancelled",csaCancelled,64);
        owner.setProperty("Ath9kFamilyChannelSwitchActions",actionSwitches,64);
        owner.setProperty("Ath9kFamilyLocalRetunes",localRetunes,64);
        owner.setProperty("Ath9kFamilyTXQuiet",csaQuiet);
        owner.setProperty("Ath9kFamilyRequestedPowerTwiceDb",profile.ssidLength?requestedStationPower:0U,32);
        owner.setProperty("Ath9kFamilyRoams",roamCount,32);
        owner.setProperty("Ath9kFamilyRoamLinkHeld",roamHolding);
        owner.setProperty("Ath9kFamilyChannelSwitchPending",csaPending);
        owner.setProperty("Ath9kFamilyChannelSwitchResuming",csaResuming);
        owner.setProperty("Ath9kFamilyChannelSwitchPreserved",csaPreserved,64);
        owner.setProperty("Ath9kFamilyPreservedResumes",preservedResumes,64);
        owner.setProperty("Ath9kFamilyPreservedSequences",preservedSequences,64);
        owner.setProperty("Ath9kFamilyPowerRestorations",powerRestorations,64);
        owner.setProperty("Ath9kFamilyChannelSwitchTXDrops",csaTXDrops,64);
        owner.setProperty("Ath9kFamilyDMAActive",running);
        owner.setProperty("Ath9kFamilyRXWindowBytes",uint64_t(windowCount())*sizeof(RXWindow),64);
        owner.setProperty("Ath9kFamilyRXWindowPeakBytes",uint64_t(rxWindowPeak)*sizeof(RXWindow),64);
        owner.setProperty("Ath9kFamilyRXWindowFrees",rxWindowFrees,64);
        owner.setProperty("Ath9kFamilyRXWindowFailures",rxWindowFailures,64);
        owner.setProperty("Ath9kFamilyDMAPoolBytes",uint64_t(memory?kTotalBytes:0),64);
        owner.setProperty("Ath9kFamilyANIExpiries",aniExpiries,64);
        owner.setProperty("Ath9kFamilyWaitingForAP",waitingForAP);
        owner.setProperty("Ath9kFamilyAPWaits",apWaits,64);
        owner.setProperty("Ath9kFamilyAPReturns",apReturns,64);
        owner.setProperty("Ath9kFamilyBuffersRetained",quarantined);
        owner.setProperty("Ath9kFamilyRXDescriptors",rxDescriptors,64);
        owner.setProperty("Ath9kFamilyRXStatusInvalidRecords",rxStatusInvalidRecords,64);
        if(!board.enhanced){
            owner.setProperty("Ath9kFamilyRXStatusReadRetries",rxStatusReadRetries,64);
            owner.setProperty("Ath9kFamilyRXStatusRecovered",rxStatusRecovered,64);
            owner.setProperty("Ath9kFamilyRXStatusDeferred",rxStatusDeferred,64);
            owner.setProperty("Ath9kFamilyRXLostDone",rxLostDone,64);
            owner.setProperty("Ath9kFamilyTXStatusRecovered",txStatusRecovered,64);
            owner.setProperty("Ath9kFamilyTXStatusDeferred",txStatusDeferred,64);
            owner.setProperty("Ath9kFamilyTXStatusBusy",txStatusBusy,64);
        }
        owner.setProperty("Ath9kFamilyHealthChecks",healthChecks,64);
        owner.setProperty("Ath9kFamilyMACHangs",macHangs,64);
        owner.setProperty("Ath9kFamilyRXInactive",rxInactive,64);
        owner.setProperty("Ath9kFamilyHealthRecoveryAttempts",healthRecoveryAttempts,64);
        owner.setProperty("Ath9kFamilyHealthRecoveries",healthRecoveries,64);
        owner.setProperty("Ath9kFamilyLastHealthFault",lastHealthFault);
        owner.setProperty("Ath9kFamilyRXErrors",rxDrops,64);
        owner.setProperty("Ath9kFamilyRXCRC",rxCRC,64);
        owner.setProperty("Ath9kFamilyRXPHY",rxPHY,64);
        owner.setProperty("Ath9kFamilySpectralRuns",spectralRuns,64);
        owner.setProperty("Ath9kFamilySpectralHT40Samples",spectralWide,64);
        owner.setProperty("Ath9kFamilySpectralLowerBin",widePeak.lower.bin,8);
        owner.setProperty("Ath9kFamilySpectralUpperBin",widePeak.upper.bin,8);
        owner.setProperty("Ath9kFamilySpectralSamples",spectralSamples,64);
        owner.setProperty("Ath9kFamilySpectralRejected",spectralRejected,64);
        owner.setProperty("Ath9kFamilySpectralChannel",spectralChannel,8);
        owner.setProperty("Ath9kFamilySpectralPeakBin",spectralPeak.bin,8);
        owner.setProperty("Ath9kFamilySpectralMagnitude",spectralPeak.magnitude,16);
        owner.setProperty("Ath9kFamilySpectralExponent",spectralPeak.exponent,8);
        owner.setProperty("Ath9kDFSClientEnabled",dfsEnabled());
        owner.setProperty("Ath9kDFSClientActive",bool(dfs.home&&dfs.live(now())));
        owner.setProperty("Ath9kDFSClientStops",dfs.stops,32);
        owner.setProperty("Ath9kDFSClientPowerTwiceDb",dfs.power,8);
        owner.setProperty("Ath9kFamilyDFSObservation",unsigned(observation.state),8);
        owner.setProperty("Ath9kFamilyDFSObservationChannel",observation.channel,32);
        owner.setProperty("Ath9kFamilyDFSObservationMs",observation.last-observation.started,64);
        owner.setProperty("Ath9kFamilyRadarTrains",radarTrains,64);
        owner.setProperty("Ath9kFamilyRadarTrainType",radarTrainType,8);
        owner.setProperty("Ath9kFamilyRadarTrainRegion",radarTrainRegion,8);
        owner.setProperty("Ath9kFamilyRadarTrainChannel",radarTrainChannel,8);
        if(spectrum.sequence){
            owner.setProperty("Ath9kFamilyFFTChannel",spectrumChannel,8);
            owner.setProperty("Ath9kFamilyFFTTimestamp",spectrum.timestamp,32);
            owner.setProperty("Ath9kFamilyFFTBins",spectrum.hex);
            owner.setProperty("Ath9kFamilyFFTSequence",spectrum.sequence,64);
        }
        owner.setProperty("Ath9kFamilyRadarDwells",radarDwells,64);
        owner.setProperty("Ath9kFamilyRadarPulses",radarPulses,64);
        owner.setProperty("Ath9kFamilyRadarChannel",radarChannel,8);
        owner.setProperty("Ath9kFamilyRadarPulseWidthRaw",radarWidth,8);
        owner.setProperty("Ath9kFamilyRXDecrypt",rxDecrypt,64);
        owner.setProperty("Ath9kFamilyRXMIC",rxMIC,64);
        owner.setProperty("Ath9kFamilyRXDMAInvalid",rxDMAInvalid,64);
        owner.setProperty("Ath9kFamilyRXDMAAssembled",rxDMAAssembled,64);
        owner.setProperty("Ath9kFamilyRXDrainPeak",rxDrainPeak,32);
        owner.setProperty("Ath9kFamilyRXBudgetHits",rxBudgetHits,64);
        owner.setProperty("Ath9kFamilyRXTimeBudgetHits",rxTimeBudgetHits,64);
        owner.setProperty("Ath9kFamilyRXServicePasses",rxServicePasses,64);
        owner.setProperty("Ath9kFamilyRXServiceTotalUs",rxServiceTotalUs,64);
        owner.setProperty("Ath9kFamilyRXServiceMaxUs",rxServiceMaxUs,64);
        owner.setProperty("Ath9kFamilyRXReorderReleasePeak",rxReorderReleasePeak,32);
        owner.setProperty("Ath9kFamilyRXContinuationArms",rxContinuationArms,64);
        owner.setProperty("Ath9kFamilyTXSTBCPlans",stbcFrames,64);
        owner.setProperty("Ath9kFamilyTXLDPCPlans",ldpcFrames,64);
        owner.setProperty("Ath9kFamilyPollUnder100us",pollLatency[0],64);
        owner.setProperty("Ath9kFamilyPoll100usTo1ms",pollLatency[1],64);
        owner.setProperty("Ath9kFamilyPoll1To10ms",pollLatency[2],64);
        owner.setProperty("Ath9kFamilyPoll10To100ms",pollLatency[3],64);
        owner.setProperty("Ath9kFamilyPollAtLeast100ms",pollLatency[4],64);
        owner.setProperty("Ath9kFamilyPollLatenessMaxUs",pollLatenessMaxUs,64);
        owner.setProperty("Ath9kFamilyRXDeliveryDrops",rxDeliveryDrops,64);
        owner.setProperty("Ath9kFamilyRXCryptoDrops",rxCryptoDrops,64);
        owner.setProperty("Ath9kFamilyTXCompleted",txDone,64);
        owner.setProperty("Ath9kFamilyTXErrors",txErrors,64);
        owner.setProperty("Ath9kFamilyTXInFlight",txInFlight,32);
        owner.setProperty("Ath9kFamilyTXInFlightPeak",txPeak,32);
        owner.setProperty("Ath9kFamilyTXNoACKs",txNoACKs,64);
        owner.setProperty("Ath9kFamilyTXUnderruns",txUnderruns,64);
        owner.setProperty("Ath9kFamilyTXFiltered",txFiltered,64);
        owner.setProperty("Ath9kFamilyTXTransportErrors",txTransportErrors,64);
        owner.setProperty("Ath9kFamilyTXContradictoryBA",txContradictoryBA,64);
        owner.setProperty("Ath9kFamilyTXMissingBA",txMissingBA,64);
        owner.setProperty("Ath9kFamilyRetryPending",retryDue!=0);
        owner.setProperty("Ath9kFamilyRetryDueMs",retryDue,64);
        owner.setProperty("Ath9kFamilyDelayedAttempts",delayedAttempts,64);
        owner.setProperty("Ath9kFamilyProactiveRoams",proactiveRoams,64);
        owner.setProperty("Ath9kFamilyDynAckIdleRestores",dynIdleRestores,64);
        owner.setProperty("Ath9kFamilyDynAckDeferrals",dynDeferrals,64);
        owner.setProperty("Ath9kFamilyDynAckActive",dyn.active);
        owner.setProperty("Ath9kFamilyDynAckMeanUs",dyn.mean,32);
        owner.setProperty("Ath9kFamilyDynAckJitterUs",dyn.jitter,32);
        owner.setProperty("Ath9kFamilyPowerReductions",powerReductions,64);
        owner.setProperty("Ath9kFamilyJoinPowerRetries",joinPowerRetries,64);
        owner.setProperty("Ath9kFamilyTXBAExpired",blockAck.expiredTX,64);
        owner.setProperty("Ath9kFamilyRXBAExpired",blockAck.expiredRX,64);
        owner.setProperty("Ath9kFamilyTXBARequestTimeouts",blockAck.requestTimeouts,64);
        owner.setProperty("Ath9kFamilyTXBALateResponses",blockAck.lateResponses,64);
        owner.setProperty("Ath9kFamilyTXBARenegotiations",blockAck.renegotiations,64);
        owner.setProperty("Ath9kFamilyTXBatchRadioLosses",txBatchRadioLosses,64);
        owner.setProperty("Ath9kFamilyTXAttemptClamps",txAttemptClamps,64);
        owner.setProperty("Ath9kFamilyTXGrouped",txGrouped,64);
        owner.setProperty("Ath9kFamilyTXFinalSTBC",txFinalSTBC,64);
        owner.setProperty("Ath9kFamilyTXFinalSGI",txFinalSGI,64);
        owner.setProperty("Ath9kFamilyTXFinalWide",txFinalWide,64);
        owner.setProperty("Ath9kFamilyTXBAHealthChecks",txBAHealthChecks,64);
        owner.setProperty("Ath9kFamilySurveyCycles",surveyCycles,64);
        owner.setProperty("Ath9kFamilySurveyBusy",surveyBusy,64);
        owner.setProperty("Ath9kFamilySurveyRX",surveyRX,64);
        owner.setProperty("Ath9kFamilySurveyTX",surveyTX,64);
        owner.setProperty("Ath9kFamilySurveyRejected",surveyRejected,64);
        owner.setProperty("Ath9kFamilyPowerDeferred",powerDeferred,64);
        owner.setProperty("Ath9kFamilyWoWFallbacks",wowFallbacks,64);
        owner.setProperty("Ath9kFamilySleepCount",suspendCount,64);
        owner.setProperty("Ath9kFamilyResumeCount",resumeCount,64);
        owner.setProperty("Ath9kFamilyTXBatchRound0",txBatchRounds[0],64);
        owner.setProperty("Ath9kFamilyTXUnconfirmedRound0",txUnconfirmedRounds[0],64);
        owner.setProperty("Ath9kFamilyTXFinalNSS1",txHTCompletions[0],64);
        owner.setProperty("Ath9kFamilyTXBatchRound1",txBatchRounds[1],64);
        owner.setProperty("Ath9kFamilyTXUnconfirmedRound1",txUnconfirmedRounds[1],64);
        owner.setProperty("Ath9kFamilyTXFinalNSS2",txHTCompletions[1],64);
        owner.setProperty("Ath9kFamilyTXBatchRound2",txBatchRounds[2],64);
        owner.setProperty("Ath9kFamilyTXUnconfirmedRound2",txUnconfirmedRounds[2],64);
        owner.setProperty("Ath9kFamilyTXFinalNSS3",txHTCompletions[2],64);
        owner.setProperty("Ath9kFamilyTXBatchUpTo4",txBatchSize[0],64);
        owner.setProperty("Ath9kFamilyTXBatchUpTo8",txBatchSize[1],64);
        owner.setProperty("Ath9kFamilyTXBatchUpTo16",txBatchSize[2],64);
        owner.setProperty("Ath9kFamilyTXBatchUpTo32",txBatchSize[3],64);
        owner.setProperty("Ath9kFamilyTXBatchTID0",batchTID[0],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID0",lostTID[0],64);
        owner.setProperty("Ath9kFamilyTXBatchTID1",batchTID[1],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID1",lostTID[1],64);
        owner.setProperty("Ath9kFamilyTXBatchTID2",batchTID[2],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID2",lostTID[2],64);
        owner.setProperty("Ath9kFamilyTXBatchTID3",batchTID[3],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID3",lostTID[3],64);
        owner.setProperty("Ath9kFamilyTXBatchTID4",batchTID[4],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID4",lostTID[4],64);
        owner.setProperty("Ath9kFamilyTXBatchTID5",batchTID[5],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID5",lostTID[5],64);
        owner.setProperty("Ath9kFamilyTXBatchTID6",batchTID[6],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID6",lostTID[6],64);
        owner.setProperty("Ath9kFamilyTXBatchTID7",batchTID[7],64);
        owner.setProperty("Ath9kFamilyTXInvalidBATID7",lostTID[7],64);
        owner.setProperty("Ath9kFamilyLoadTransitions",loadTransitions,64);
        owner.setProperty("Ath9kFamilyOtherBusyPct",radioLoad.busy,32);
        owner.setProperty("Ath9kFamilyLoadValid",radioLoad.valid>=3&&now()>=radioLoad.last&&now()-radioLoad.last<=1500);
        owner.setProperty("Ath9kFamilyCongested",radioLoad.high(now()));
        owner.setProperty("Ath9kFamilyTXBudgetUs",txBudget(0,now()),32);
        owner.setProperty("Ath9kFamilyTXRetryBudgetUs",txBudget(1,now()),32);
        owner.setProperty("Ath9kFamilyDynAckTimeoutUs",dyn.current,32);
        owner.setProperty("Ath9kFamilyDynAckSamples",dyn.samples,64);
        owner.setProperty("Ath9kFamilyDynAckUpdates",dyn.changes,64);
        owner.setProperty("Ath9kFamilyAssociationSerial",associationSerial,64);
        owner.setProperty("Ath9kFamilyHTProbes",htRates.probes,64);
        owner.setProperty("Ath9kFamilyRegulatoryNarrowings",regulatoryNarrowings,64);
        owner.setProperty("Ath9kFamilyHTBatchEstimates",htRates.aggregateEstimates,64);
        owner.setProperty("Ath9kFamilyHTRobustFallbacks",htRates.betterFallbacks,64);
        owner.setProperty("Ath9kFamilyHTProbeACKs",htRates.probeACKs,64);
        owner.setProperty("Ath9kFamilyTXProbeSkips",probeSkips,64);
        owner.setProperty("Ath9kFamilyHTExtendedHolds",htRates.extendedHolds,64);
        owner.setProperty("Ath9kFamilyHTStreamFallbacks",htRates.streamFallbacks,64);
        owner.setProperty("Ath9kFamilyTXTimeouts",txTimeouts,64);
        if(shared9287){
            owner.setProperty("Ath9kFamilyTXAMPDUDisabled",tx9287NoAMPDU);
            owner.setProperty("Ath9kFamilyTXSTBCDisabled",tx9287NoSTBC);
        }
        if(adaptiveLegacy){
            owner.setProperty("Ath9kFamilyTXLegacySingleBatch",legacySingleBatch);
            owner.setProperty("Ath9kFamilyTXLegacyFallbackGeneration",legacyFallbackGeneration,32);
        }
        if(shared9287||adaptiveLegacy){
            owner.setProperty("Ath9kFamilyTXExtraRecoveryAttempts",txExtraRecoveries,64);
            if(txTimeouts){
                const auto &s=lastTXStall;
                owner.setProperty("Ath9kFamilyTXStallGeneration",s.generation,32);
                owner.setProperty("Ath9kFamilyTXStallQueue",s.queue,32);
                owner.setProperty("Ath9kFamilyTXStallMembers",s.members,32);
                owner.setProperty("Ath9kFamilyTXStallAgeMs",s.ageMs,32);
                owner.setProperty("Ath9kFamilyTXStallBacklog",s.backlog,32);
                owner.setProperty("Ath9kFamilyTXStallRate",s.rate,32);
                owner.setProperty("Ath9kFamilyTXStallSTBC",s.stbc);
                owner.setProperty("Ath9kFamilyTXStallControl",s.control);
                owner.setProperty("Ath9kFamilyTXStallValid",s.valid);
                owner.setProperty("Ath9kFamilyTXStallPending",s.pending,32);
                owner.setProperty("Ath9kFamilyTXStallEnabled",s.enabled);
                owner.setProperty("Ath9kFamilyTXStallDone",s.done);
                owner.setProperty("Ath9kFamilyTXStallPosition",s.position);
                if(adaptiveLegacy){
                    owner.setProperty("Ath9kFamilyTXStallLinked",s.linked);
                    owner.setProperty("Ath9kFamilyTXStallChains",s.chains,32);
                    owner.setProperty("Ath9kFamilyTXStallFinalDone",s.finalDone);
                }
            }
        }
        owner.setProperty("Ath9kFamilyTXRecoveryAttempts",txRecoveryAttempts,64);
        owner.setProperty("Ath9kFamilyTXRecoveries",txRecoveries,64);
        owner.setProperty("Ath9kFamilyTXStatusReadRetries",txStatusReadRetries,64);
        owner.setProperty("Ath9kFamilyTXStatusInvalidRecords",txStatusInvalidRecords,64);
        owner.setProperty("Ath9kFamilyDMARecoveryAttempts",dmaRecoveryAttempts,64);
        owner.setProperty("Ath9kFamilyDMARecoveries",dmaRecoveries,64);
        owner.setProperty("Ath9kFamilyTXBARequests",blockAck.requests,64);
        owner.setProperty("Ath9kFamilyTXBAResponses",blockAck.responses,64);
        owner.setProperty("Ath9kFamilyTXAggregates",txAggregates,64);
        owner.setProperty("Ath9kFamilyTXAggregateMPDUs",txAggregateMPDUs,64);
        owner.setProperty("Ath9kFamilyTXAggregateInFlightPeak",txAggregatePeak,32);
        owner.setProperty("Ath9kFamilyTXLargestAggregateBytes",txLargestAggregate,32);
        owner.setProperty("Ath9kFamilyTXPartialBA",txPartialBA,64);
        owner.setProperty("Ath9kFamilyTXCompleteBA",txCompleteBA,64);
        owner.setProperty("Ath9kFamilyTXEmptyBA",txEmptyBA,64);
        owner.setProperty("Ath9kFamilyTXNoValidBA",txNoValidBA,64);
        owner.setProperty("Ath9kFamilyTXAggregateTransport",txAggregateTransport,64);
        owner.setProperty("Ath9kFamilyTXFailedAggregates",txEmptyBA+txNoValidBA+txAggregateTransport,64);
        owner.setProperty("Ath9kFamilyTXWrongBATID",txWrongBATID,64);
        owner.setProperty("Ath9kFamilyTXBARs",txBARs,64);
        owner.setProperty("Ath9kFamilyTXBARFailures",txBARFailures,64);
        owner.setProperty("Ath9kFamilyTXAggregateRetries",txAggregateRetries,64);
        owner.setProperty("Ath9kFamilyTXAggregateDrops",txAggregateDrops,64);
        owner.setProperty("Ath9kFamilyTXBatchReductions",txBatchReductions,64);
        owner.setProperty("Ath9kFamilyTXBatchIncreases",txBatchIncreases,64);
        owner.setProperty("Ath9kFamilyTXRetryLimitDrops",txRetryLimitDrops,64);
        owner.setProperty("Ath9kFamilyTXRetryQueueDrops",txRetryQueueDrops,64);
        owner.setProperty("Ath9kFamilyTXRetrySessionDrops",txRetrySessionDrops,64);
        owner.setProperty("Ath9kFamilyTXConfiguredDepth",configuredAggregateDepth,32);
        owner.setProperty("Ath9kFamilyTXAggregateDepth",!configuredAggregateDepth?0U:board.ar9485?ar9485AggregateDepth:shared9287?(tx9287NoAMPDU?0U:1U):legacySingleBatch?1U:kTXAggregateDepth,32);
        owner.setProperty("Ath9kFamilyTXMaxAggregateMPDUs",maxAggregateMembers,32);
        owner.setProperty("Ath9kFamilyTXLegacyDoubleBatches",legacyDoubleBatches,64);
        owner.setProperty("Ath9kFamilyTXAggregateDepthFallbacks",txAggregateDepthFallbacks,64);
        owner.setProperty("Ath9kFamilyTXAggregateLimitHits",txAggregateLimitHits,64);
        owner.setProperty("Ath9kFamilyTXAverageAggregateBytes",txAverageAggregateBytes,32);
        owner.setProperty("Ath9kFamilyTXRetryAggregateMPDUs",txRetryAggregateMPDUs,64);
        owner.setProperty("Ath9kFamilyTXSparseBA",txSparseBA,64);
        owner.setProperty("Ath9kFamilyHTBurstReductions",htRates.burstReductions,64);
        owner.setProperty("Ath9kFamilyTXLegacyRefills",txLegacyRefills,64);
        owner.setProperty("Ath9kFamilyTXEarlyRefills",txEarlyRefills,64);
        AthFamilyRadioStats rf={};
        if(hal)ath_family_radio_stats(hal,&rf);
        owner.setProperty("Ath9kFamilyAntennaDiversity",rf.antennaActive);
        owner.setProperty("Ath9kFamilyAntennaUpdates",rf.antennaUpdates,32);
        owner.setProperty("Ath9kFamilyAntennaSamples",rf.antennaSamples,32);
        owner.setProperty("Ath9kFamilyAntennaSkipped",rf.antennaSkipped,32);
        owner.setProperty("Ath9kFamilyThermalUpdates",rf.thermalUpdates,32);
        owner.setProperty("Ath9kFamilyThermalSkipped",rf.thermalSkipped,32);
        owner.setProperty("Ath9kFamilyThermalMask",rf.thermalMask,8);
        owner.setProperty("Ath9kFamilyThermalRaw",rf.thermalRaw,8);
        owner.setProperty("Ath9kFamilyPowerCeilingTwiceDb",rf.powerCeiling,32);
        owner.setProperty("Ath9kFamilyDescriptorCeilingTwiceDb",rf.descriptorCeiling,32);
        owner.setProperty("Ath9kFamilyBluetoothScheme",rf.btScheme,32);
        owner.setProperty("Ath9kFamilyMCIRealtime",rf.mciActive?rf.btRealtime:0U,32);
        owner.setProperty("Ath9kFamilyMCIActive",rf.mciActive);
        owner.setProperty("Ath9kFamilyBTWireSamples",rf.wireSamples,32);
        owner.setProperty("Ath9kFamilyBTWireReleases",rf.wireReleases,32);
        owner.setProperty("Ath9kFamilyBTWirePriority",rf.wirePriority);
        owner.setProperty("Ath9kFamilyBTWireScanning",rf.wireScanning);
        owner.setProperty("Ath9kFamilyPowerSaveEnabled",ps.enabled);
        owner.setProperty("Ath9kFamilyPowerEntries",ps.entries,64);
        owner.setProperty("Ath9kFamilyPowerExits",ps.exits,64);
        owner.setProperty("Ath9kFamilyPowerDozes",ps.dozes,64);
        owner.setProperty("Ath9kFamilyPowerWakes",ps.wakes,64);
        owner.setProperty("Ath9kFamilyUAPSDFallbacks",uapsdFallbacks,64);
        owner.setProperty("Ath9kFamilyUAPSDNegotiated",authorizedLink&&ps.enabled&&
            station.uapsdRequested&&station.qosActive()&&station.htPeer.uapsd);
        owner.setProperty("Ath9kFamilyRoamOwner",!authorizedLink?"offline":
            station.config.externalMLME?"supplicant":proactiveRoam&&!dfs.home?"native-proactive":"native");
        owner.setProperty("Ath9kFamilyUAPSDRestarts",uapsdRestarts,64);
        owner.setProperty("Ath9kFamilyUAPSDPaused",uapsdPolicy.suspended);
        owner.setProperty("Ath9kFamilyPowerNapMs",napTotal,64);
        owner.setProperty("Ath9kFamilyPowerNaps",napCount,64);
        owner.setProperty("Ath9kFamilyResumeLinks",resumeLinks,64);
        owner.setProperty("Ath9kFamilyResumeLinkMs",resumeLinkMs,64);
        owner.setProperty("Ath9kFamilyWoWUnknown",wakeUnknown,64);
        owner.setProperty("Ath9kFamilyWoWPattern",wakePattern,64);
        owner.setProperty("Ath9kFamilyWoWBeacon",wakeBeacon,64);
        owner.setProperty("Ath9kFamilyWoWMagic",wakeMagic,64);
        owner.setProperty("Ath9kFamilyGTKRekeyOffload",false);
        owner.setProperty("Ath9kFamilyUAPSDTriggers",uapsdTriggers,64);
        owner.setProperty("Ath9kFamilyUAPSDEOSP",uapsdEOSP,64);
        owner.setProperty("Ath9kFamilyUAPSDTimeouts",uapsdTimeouts,64);
        owner.setProperty("Ath9kFamilyWoWArmed",magicArmed);
        owner.setProperty("Ath9kFamilyPAPRDActive",rf.paprdActive);
        owner.setProperty("Ath9kFamilyPAPRDChains",rf.paprdTrained,32);
        owner.setProperty("Ath9kFamilyPAPRDFailures",rf.paprdFailures,32);
        owner.setProperty("Ath9kFamilyMCIMessages",rf.mciMessages,32);
        owner.setProperty("Ath9kFamilyMCIHandles",rf.btHandles,8);
        owner.setProperty("Ath9kFamilyMCIPriority",rf.btPriority,8);
        owner.setProperty("Ath9kFamilyMCIUpdates",rf.btUpdates,32);
        owner.setProperty("Ath9kFamilyMCIIgnored",rf.btIgnored,32);
        const char *keys[4]={"Ath9kFamilyAirtimeBEUs","Ath9kFamilyAirtimeBKUs","Ath9kFamilyAirtimeVIUs","Ath9kFamilyAirtimeVOUs"};
        for(unsigned i=0;i<4;++i)owner.setProperty(keys[i],airtimeUs[i],64);
        owner.setProperty("Ath9kFamilyTXFlowBypasses",txFlowBypasses,64);
        owner.setProperty("Ath9kFamilyTXIdleWithBacklogEvents",txIdleWithBacklogEvents,64);
        owner.setProperty("Ath9kFamilyTXIdleWithBacklogTotalUs",txIdleWithBacklogTotalUs,64);
        owner.setProperty("Ath9kFamilyTXIdleWithBacklogMaxUs",txIdleWithBacklogMaxUs,64);
        owner.setProperty("Ath9kHardwareCCMPTXRequested",hardwareTXRequested());
        owner.setProperty("Ath9kHardwareCCMPTXProgrammed",hardwareTXReady());
        owner.setProperty("Ath9kHardwareCCMPInstalls",hwKeyInstalls,64);
        owner.setProperty("Ath9kHardwareCCMPFailures",hwKeyFailures,64);
        owner.setProperty("Ath9kHardwareCCMPFrames",hwCCMPFrames,64);
        owner.setProperty("Ath9kHardwareCCMPRXEnabled",hwRXMask!=0);
        owner.setProperty("Ath9kHardwareCCMPRXFrames",hwRXFrames,64);
        owner.setProperty("Ath9kHardwareCCMPRXRejected",hwRXRejected,64);
        owner.setProperty("Ath9kFamilyRXCCMPTransactions",hwRXTransactions,64);
        owner.setProperty("Ath9kFamilyTXSoftwareCCMPCalls",txSoftwareCCMPCalls,64);
        owner.setProperty("Ath9kFamilyTXAMSDUs",txAMSDUs,64);
        owner.setProperty("Ath9kFamilyTXAMSDUMSDUs",txAMSDUMSDUs,64);
        owner.setProperty("Ath9kFamilyTXSoftwareCCMPUs",txSoftwareCCMPUs,64);
        owner.setProperty("Ath9kFamilyTXHardwareCCMPPrepareCalls",txHardwareCCMPPrepareCalls,64);
        owner.setProperty("Ath9kFamilyTXHardwareCCMPPrepareUs",txHardwareCCMPPrepareUs,64);
        owner.setProperty("Ath9kFamilyRXSoftwareCCMPCalls",rxSoftwareCCMPCalls,64);
        owner.setProperty("Ath9kFamilyRXSoftwareCCMPUs",rxSoftwareCCMPUs,64);
        const char *acKeys[]={"Ath9kFamilyTXCompletedBE","Ath9kFamilyTXCompletedBK",
            "Ath9kFamilyTXCompletedVI","Ath9kFamilyTXCompletedVO"};
        for(unsigned ac=0;ac<AthFamilyTxQueues;++ac)
            owner.setProperty(acKeys[ac],txACCompleted[ac],64);
        char rateCounts[1248]={};
        size_t used=0;
        for(unsigned mcs=0;mcs<24;++mcs){
            uint64_t attempts=0,acks=0;
            for(unsigned v=0;v<4;++v)if(htRates.variants&(1U<<v)){
                const auto &sample=htRates.sample(v,mcs);
                attempts+=sample.attempts;acks+=sample.successes;
            }
            if(!attempts)continue;
            const auto n=snprintf(rateCounts+used,sizeof(rateCounts)-used,
                "%s%u:%llu/%llu",used?",":"",mcs,
                static_cast<unsigned long long>(attempts),static_cast<unsigned long long>(acks));
            if(n<=0||size_t(n)>=sizeof(rateCounts)-used)break;
            used+=size_t(n);
        }
        owner.setProperty("Ath9kFamilyTXMCSAttemptsACKs",rateCounts);
        for(unsigned pass=0;pass<2;++pass){
            const auto *counts=pass?delivery.repeat:delivery.first;
            used=0;rateCounts[0]=0;
            for(unsigned i=0;i<24;++i){
                if(!counts[i].attempts)continue;
                const auto n=snprintf(rateCounts+used,sizeof(rateCounts)-used,"%s%u:%llu/%llu",used?",":"",i,
                    static_cast<unsigned long long>(counts[i].attempts),static_cast<unsigned long long>(counts[i].acks));
                if(n<=0||size_t(n)>=sizeof(rateCounts)-used)break;
                used+=size_t(n);
            }
            owner.setProperty(pass?"Ath9kFamilyTXMCSRetry":"Ath9kFamilyTXMCSFirst",rateCounts);
        }
        // Reuse the same buffer, keeping the kernel stack independent of the
        // number of supported width/GI combinations.
        const char *modes[]={"Ath9kFamilyMCS20Long","Ath9kFamilyMCS20Short",
                             "Ath9kFamilyMCS40Long","Ath9kFamilyMCS40Short"};
        for(unsigned v=0;v<4;++v){
            rateCounts[0]=0;used=0;
            if(htRates.variants&(1U<<v))for(unsigned mcs=0;mcs<24;++mcs){
                const auto &s=htRates.sample(v,mcs);
                if(!s.attempts)continue;
                const auto n=snprintf(rateCounts+used,sizeof(rateCounts)-used,
                    "%s%u:%llu/%llu",used?",":"",mcs,
                    static_cast<unsigned long long>(s.attempts),static_cast<unsigned long long>(s.successes));
                if(n<=0||size_t(n)>=sizeof(rateCounts)-used)break;
                used+=size_t(n);
            }
            owner.setProperty(modes[v],rateCounts);
        }
        owner.setProperty("Ath9kFamilyIRQCalls",irqCalls,64);
        owner.setProperty("Ath9kFamilyIRQHandledCallbacks",handledCallbacks,64);
        owner.setProperty("Ath9kFamilyIRQDeliveryVerified",irqEnabled&&irqDeliveryVerified);
        owner.setProperty("Ath9kFamilyIRQFallbacks",irqFallbacks,64);
        owner.setProperty("Ath9kFamilyIRQRXOverruns",irqRXOverruns,64);
        owner.setProperty("Ath9kFamilyIRQRXEOL",irqRXEOL,64);
        owner.setProperty("Ath9kFamilyIRQGTT",irqGTT,64);
        owner.setProperty("Ath9kFamilyIRQCST",irqCST,64);
        owner.setProperty("Ath9kFamilyIRQGTTChecks",gttChecks,64);
        owner.setProperty("Ath9kFamilyIRQTXTimeouts",irqTXTimeouts,64);
        owner.setProperty("Ath9kFamilyIRQEnabled",irqEnabled);
        owner.setProperty("Ath9kFamilyIRQReadRetries",irqReadRetries,64);
        owner.setProperty("Ath9kFamilyIRQFaults",irqFaults,64);
        owner.setProperty("Ath9kFamilyIRQLastFault",lastIRQFaultReason);
        owner.setProperty("Ath9kFamilyIRQLastSyncCause",lastIRQFault.syncCause,32);
        owner.setProperty("Ath9kFamilyIRQLastPending",lastIRQFault.pending,32);
        owner.setProperty("Ath9kFamilyIRQLastWatchdog",lastIRQFault.watchdog,32);
        owner.setProperty("Ath9kFamilyIRQLastFaultRegister",lastIRQFaultRegister,32);
        owner.setProperty("Ath9kFamilyIRQLastFaultPolling",lastIRQFaultPolling);
        owner.setProperty("Ath9kFamilyIRQLastFaultIRQEnabled",lastIRQFaultIRQEnabled);
        owner.setProperty("Ath9kFamilyIRQRecoveryAttempts",irqRecoveryAttempts,64);
        owner.setProperty("Ath9kFamilyIRQRecoveries",irqRecoveries,64);
        owner.setProperty("Ath9kFamilyBeacons",beacons,64);
        owner.setProperty("Ath9kFamilyBackgroundProbes",backgroundProbes,64);
        owner.setProperty("Ath9kFamilyBackgroundPassiveFallbacks",backgroundFallbacks,64);
        owner.setProperty("Ath9kFamilyMissingChannel",missingChannel,64);
        owner.setProperty("Ath9kFamilyAdjacentChannel",adjacentChannel,64);
        owner.setProperty("Ath9kFamilyBSSCount",cache.count,32);
        owner.setProperty("Ath9kFamilyBSSEvictions",cache.evictions,64);
        owner.setProperty("Ath9kFamilyScanRequestedMask",scanRequestedMask&ATH9K_CHANNEL_MASK_2GHZ,16);
        owner.setProperty("Ath9kFamilyScanCompletedMask",scanCompletedMask&ATH9K_CHANNEL_MASK_2GHZ,16);
        owner.setProperty("Ath9kFamilyScanRequestedMask5GHz",scanRequestedMask>>Ath9kChannels2GHz,32);
        owner.setProperty("Ath9kFamilyScanCompletedMask5GHz",scanCompletedMask>>Ath9kChannels2GHz,32);
        owner.setProperty("Ath9kFamilyScanProbeSubmissions",scanProbeSubmissions,64);
        owner.setProperty("Ath9kFamilyBackgroundScanning",background.phase!=Visit::None);
        owner.setProperty("Ath9kFamilyBackgroundVisits",backgroundVisits,64);
        owner.setProperty("Ath9kFamilyBackgroundFastChanges",backgroundFastChanges,64);
        owner.setProperty("Ath9kFamilyBackgroundFastFallbacks",backgroundFastFallbacks,64);
        owner.setProperty("Ath9kFamilyBackgroundCompletions",backgroundCompletions,64);
        owner.setProperty("Ath9kFamilyBackgroundFailures",backgroundFailures,64);
        owner.setProperty("Ath9kExternalSMEActive",external&&external->active);
        owner.setProperty("Ath9kExternalAuthPreparationPending",external&&external->readyPending);
        owner.setProperty("Ath9kExternalAuthRequests",external?external->authRequests:0,64);
        owner.setProperty("Ath9kExternalAuthFramesQueued",external?external->authFramesQueued:0,64);
        owner.setProperty("Ath9kExternalAuthResponses",external?external->authResponses:0,64);
        owner.setProperty("Ath9kExternalLastAuthStatus",external?external->lastAuthStatus:0,16);
        owner.setProperty("Ath9kExternalLastAssociationStatus",external?external->lastAssociationStatus:0,16);
        owner.setProperty("Ath9kExternalAssociationResponses",external?external->associationResponses:0,64);
        owner.setProperty("Ath9kPMFNegotiated",security&&security->pmf.negotiated);
        owner.setProperty("Ath9kFamilyHT20Negotiated",station.htActive);
        owner.setProperty("Ath9kFamilyHT40Negotiated",station.ht40Active);
        owner.setProperty("Ath9kFamilyPeer20Only",station.peer20Only);
        owner.setProperty("Ath9kFamilyProgrammedWidthMHz",secondary?40U:20U,8);
        owner.setProperty("Ath9kFamilyHT40Fallback",forceHT20);
        owner.setProperty("Ath9kFamilyHT40CoexistenceReports",coexistenceReports,64);
        owner.setProperty("Ath9kFamilyHT40CoexistenceScans",coexistenceScans,64);
        owner.setProperty("Ath9kFamilyHT40CoexistenceFallbacks",coexistenceFallbacks,64);
        owner.setProperty("Ath9kFamilyANISamples",aniSamples,64);
        owner.setProperty("Ath9kFamilyANIOFDMLevel",ani.ofdmLevel,8);
        owner.setProperty("Ath9kFamilyANICCKLevel",ani.cckLevel,8);
        owner.setProperty("Ath9kFamilyANIBeaconRSSI",ani.beaconRSSI,8);
        owner.setProperty("Ath9kFamilyANIBeaconRSSIValid",ani.beaconRSSIValid);
        owner.setProperty("Ath9kFamilyChannelCycles",ani.cycles,32);
        owner.setProperty("Ath9kFamilyChannelBusyCycles",ani.busy,32);
        owner.setProperty("Ath9kFamilyPeriodicIQActive",refreshingIQ);
        owner.setProperty("Ath9kFamilyPeriodicIQRetries",iqRefreshRetries,64);
        owner.setProperty("Ath9kFamilyPeriodicIQRetained",iqRefreshRetained,64);
        owner.setProperty("Ath9kFamilyPeriodicIQUpdated",iqRefreshUpdated,64);
        owner.setProperty("Ath9kFamilyPeriodicIQFaults",iqRefreshFaults,64);
        owner.setProperty("Ath9kFamilyPeriodicCalibrationRuns",periodicCalRuns,64);
        owner.setProperty("Ath9kFamilyHTProtectionMode",station.htActive?station.htPeer.protection:0,8);
        owner.setProperty("Ath9kFamilyERPProtection",configured&&station.erpProtection);
        owner.setProperty("Ath9kFamilyHTTXFrames",htTXFrames,64);
        owner.setProperty("Ath9kFamilyLegacyDataTXFrames",legacyDataTXFrames,64);
        owner.setProperty("Ath9kFamilyTXCTSFrames",ctsTXFrames,64);
        owner.setProperty("Ath9kFamilyTXRateKbps",linkTXRateKbps,32);
        owner.setProperty("Ath9kFamilyRXRateKbps",linkRXRateKbps,32);
        owner.setProperty("Ath9kFamilyTrafficPollArms",trafficPollArms,64);
        owner.setProperty("Ath9kFamilyHTRXBATIDMask",rxBATIDs,16);
        owner.setProperty("Ath9kFamilyHTRXBAAgreements",rxBAAgreements,64);
        owner.setProperty("Ath9kFamilyHTRXBAExpired",rxAgedBA,64);
        owner.setProperty("Ath9kFamilyHTRXAggregates",rxAMPDUs,64);
        owner.setProperty("Ath9kFamilyHTRXSubframes",rxAMPDUSubframes,64);
        owner.setProperty("Ath9kFamilyHTRXReorderBuffered",reorder.buffered,64);
        owner.setProperty("Ath9kFamilyHTRXReorderReleased",reorder.released,64);
        owner.setProperty("Ath9kFamilyHTRXReorderGapTimeouts",reorder.timeouts,64);
        owner.setProperty("Ath9kFamilyHTRXReorderGaps",reorder.gaps,64);
        owner.setProperty("Ath9kFamilyHTRXReorderOld",reorder.old,64);
        owner.setProperty("Ath9kStationEthernetRX",ethernetRX,64);
        owner.setProperty("Ath9kStationEthernetRXBytes",ethernetRXBytes,64);
        owner.setProperty("Ath9kStationEthernetTX",ethernetTX,64);
        owner.setProperty("Ath9kStationEthernetTXBytes",ethernetTXBytes,64);
        owner.setProperty("Ath9kStationLink",authorizedLink);
        owner.setProperty("Ath9kStationState",Station::name(station.phase));
        const auto group=security?security->supplicant.keys.groupCipher:AthSecurity::GroupCipher::Unsupported;
        owner.setProperty("Ath9kFamilyGroupCipher",group==AthSecurity::GroupCipher::TKIP?"tkip":
            group==AthSecurity::GroupCipher::CCMP?"ccmp":"none");
        owner.setProperty("Ath9kFamilyTKIPGroupRX",tkipGroupRX,64);
        owner.setProperty("Ath9kFamilyTKIPMICFailures",tkipMICFailures,64);
        owner.setProperty("Ath9kFamilyTKIPBlockedUntilMs",tkipBlockedUntil,64);
        owner.setProperty("Ath9kFamilyCalibrationReady",calibrated);
        if(shared9287){
            owner.setProperty("Ath9kFamilyStationReady",stationReady());
            owner.setProperty("Ath9kFamilyInitialCalIQDeferred",cal9287.iqDeferred);
            owner.setProperty("Ath9kFamilyInitialCalIQStopped",cal9287.iqParked);
        }
        if(shared9287&&cal9287.stage){
            owner.setProperty("Ath9kFamilyInitialCalStage",cal9287.stage);
            owner.setProperty("Ath9kFamilyInitialCalGeneration",cal9287Generation,32);
            owner.setProperty("Ath9kFamilyInitialCalElapsedMs",cal9287.elapsed,32);
            owner.setProperty("Ath9kFamilyInitialCalRXSeen",cal9287.rxSeen);
            owner.setProperty("Ath9kFamilyInitialCalNFSamples",cal9287.nfSamples,32);
            owner.setProperty("Ath9kFamilyInitialCalIQStarts",cal9287.iqStarts,32);
            owner.setProperty("Ath9kFamilyInitialCalADCStarts",cal9287.adcStarts,32);
            owner.setProperty("Ath9kFamilyInitialCalRetries",cal9287.retries,32);
            owner.setProperty("Ath9kFamilyInitialCalInvalidIQ",cal9287.invalidIQ,32);
            owner.setProperty("Ath9kFamilyInitialCalAGC",cal9287.agc,32);
            owner.setProperty("Ath9kFamilyInitialCalTiming4",cal9287.timing,32);
            owner.setProperty("Ath9kFamilyInitialCalMode",cal9287.mode,32);
            owner.setProperty("Ath9kFamilyInitialCalPHY",cal9287.phy,32);
            owner.setProperty("Ath9kFamilyInitialCalDiagSW",cal9287.diag,32);
            owner.setProperty("Ath9kFamilyInitialCalValidMask",cal9287.valid,32);
            owner.setProperty("Ath9kFamilyInitialCalNFRefreshes",cal9287.nfRefreshes,32);
            owner.setProperty("Ath9kFamilyInitialCalTriggerAGC",cal9287.triggerAGC,32);
            owner.setProperty("Ath9kFamilyInitialCalFirstTimeoutAGC",cal9287.firstTimeoutAGC,32);
            owner.setProperty("Ath9kFamilyInitialCalFirstTimeoutTiming",cal9287.firstTimeoutTiming,32);
            owner.setProperty("Ath9kFamilyInitialCalRXMask",cal9287.rxMask,32);
            owner.setProperty("Ath9kFamilyInitialCalCalMask",cal9287.calMask,32);
            owner.setProperty("Ath9kFamilyInitialCalRXFrames",cal9287.rxFrames,32);
            owner.setProperty("Ath9kFamilyInitialCalIQCCK",cal9287.iqCCK,32);
            owner.setProperty("Ath9kFamilyInitialCalIQOFDM",cal9287.iqOFDM,32);
            owner.setProperty("Ath9kFamilyInitialCalIQHT",cal9287.iqHT,32);
            owner.setProperty("Ath9kFamilyInitialCalTimeouts",cal9287.timeouts,32);
        }
        owner.setProperty("Ath9kFamilyLastCalibrationErrno",calibrationErrno,32);
        owner.setProperty("Ath9kFamilyCalibrationRecoveryAttempts",calibrationRecoveryAttempts,64);
        owner.setProperty("Ath9kFamilyCalibrationRecoveries",calibrationRecoveries,64);
        owner.setProperty("Ath9kFamilyNFState",nfState);
        owner.setProperty("Ath9kFamilyNFLastFailure",nfLastFailure);
        owner.setProperty("Ath9kFamilyNFLastAGC",nfLastAGC,32);
        owner.setProperty("Ath9kFamilyNFLoadStarts",nfLoadStarts,64);
        owner.setProperty("Ath9kFamilyNFLoadCompletions",nfLoadCompletions,64);
        owner.setProperty("Ath9kFamilyNFLoadTimeouts",nfLoadTimeouts,64);
        owner.setProperty("Ath9kFamilyNFMeasurementTimeouts",nfMeasurementTimeouts,64);
        owner.setProperty("Ath9kFamilyNFLoadDeferrals",nfLoadDeferrals,64);
        owner.setProperty("Ath9kFamilyNFLoadLateCompletions",nfLoadLateCompletions,64);
        owner.setProperty("Ath9kFamilyNFLastLoadDurationMs",nfLastLoadDurationMs,64);
        owner.setProperty("Ath9kFamilyNFLastTimeoutUptimeMs",nfLastTimeoutUptimeMs,64);
        owner.setProperty("Ath9kFamilyNFLastTimeoutDurationMs",nfLastTimeoutDurationMs,64);
        owner.setProperty("Ath9kFamilyNFLastTimeoutAGC",nfLastTimeoutAGC,32);
        owner.setProperty("Ath9kFamilyNFLastTimeoutGeneration",nfLastTimeoutGeneration,32);
        owner.setProperty("Ath9kFamilyCalibrationLastRecoveryDurationMs",calibrationLastRecoveryDurationMs,64);
        owner.setProperty("Ath9kFamilyLastFailedRegister",failureRegister?failureRegister:
            hal?ath_family_last_failed_register(hal):0U,32);
        if(owner._networkSink.publish)owner._networkSink.publish(owner._networkSink.context);
    }
    void beginRoamHold(uint64_t t)
    {
        if(authorizedLink&&publishedLink){roamHolding=true;roamHoldDeadline=t+15000;}
    }
    void link(bool up,bool preserved=false)
    {
        if(authorizedLink!=up){
            if(!up){
                measureIdleTXBacklog(false);
                if(hal)ath_family_ani_clear_beacon(hal);
                peerSignalAt=0;ani.beaconRSSI=0;
                ani.beaconRSSIValid=false;
            }
            ps.reset(up&&station.config.powerSave);
            ps.activity(now());servicePeriod=false;nextTrigger=psRetryAt=0;psLosses=0;
            uapsdPolicy={};uapsdData=false;
            if(up&&resumePending){
                const auto t=now();
                resumeLinkMs=t>=resumeAt?t-resumeAt:0;
                resumePending=false;++resumeLinks;
            }
            health.reset();
            authorizedLink=up;
            roamGuard={};
            if(up){
                joinPowerRetried=false;
                // A verified same-session resume does not start a new association.
                if(preserved)++preservedResumes;
                else ++associationSerial;
                nextRoamReview=now()+5000;
            }
            linkRXRateKbps=linkTXRateKbps=0;
            trafficPollUntil=0;
        }
        if(up)roamHolding=false;
        const bool visible=up||roamHolding;
        if(publishedLink==visible)return;
        publishedLink=visible;
        if(owner._networkSink.link)owner._networkSink.link(owner._networkSink.context,visible);
    }
    // Only CPU-owned reorder storage. A delivery callback can still
    // hold a slot until service() unwinds, even after link(false).
    uint64_t peerSignalAt=0,aniExpiries=0;
    bool trimPending=false,waitingForAP=false,apReacquiring=false;
    uint64_t rxWindowFrees=0,rxWindowFailures=0,apWaits=0,apReturns=0;
    unsigned rxWindowPeak=0;
    unsigned windowCount()const{
        unsigned used=0;
        for(const auto &entry:reorder.tids)if(entry.storage.window)++used;
        return used;
    }
    void trimWindows(uint64_t t,bool immediate){
        if(servicing){trimPending|=immediate;return;}
        trimPending=false;
        for(auto &entry:reorder.tids){
            auto &storage=entry.storage;
            if(entry.active||!storage.window)continue;
            if(!immediate){
                if(!storage.idleSince||t<storage.idleSince)storage.idleSince=t;
                if(t-storage.idleSince<2000)continue;
            }
            storage.release();++rxWindowFrees;
        }
    }
    void clearRXBlockAck()
    {
        blockAck.reset();pendingTXDelete=pendingRXDelete=0;
        missingBAStreak=0;txBAHealthAfter=0;
        reorder.reset();
        trimWindows(0,true);
        rxBATIDs=0;rxReorderCursor=0;
    }
    void clearTXAfterStop()
    {
        measureBAR(false);
        for(auto &p:probes)p.samples=0;
        strongRuns=0;strongAt=0;
        txControlActive=txLeaving=edcaCurrent=false;
        peerRatesChanged=false;
        txCount=txHead=txInFlight=txAggregatesInFlight=0;
        txAverageAggregateBytes=0;
        for(auto &queue:txQueues){queue.head=queue.used=queue.chains=queue.aggregates=0;queue.linkedPair=false;queue.progressAt=0;}
        AthSecurity::wipe(pending,sizeof(pending));
    }
    void clearSoftware()
    {
        if(background.phase!=Visit::None)++scanSerial;
        background=Background();
        if(hal){
            ath_family_cache_home_calibration(hal,false);
            ath_family_ani_clear_beacon(hal);
        }
        dfs.reset();
        link(false);configured=calibrated=acking=leaving=scanTX=false;
        initial9287=false; // Keep the last station sample for diagnosis after stop.
        nfMeasurementDeadline=nfLoadDeadline=nfLoadStartedMs=0;nfState="idle";
        rxContinuationPending=false;
        csaPending=csaQuiet=csaAnnounced=csaMoved=false;csaDeadline=0;csaChannel=0;csaPower=255;
        csaResuming=csaBeaconSeen=false;csaResumeDeadline=0;csaResetTXBA=0;resumeMoves=0;
        coexistence=Ath9k::HTCoexistence::State();
        refreshingIQ=retainedIQ=false;refreshIQ={};
        ani={};nextANI=nextPeriodicCal=periodicCalDeadline=0;secondary=0;
        peerRSSI=-127;waitingForAP=apReacquiring=false;
        clearTXAfterStop();
        htRates.reset();radioLoad={};stationPower=0;
        station.disable();fragments.reset();clearRXBlockAck();
        if(security){delete security;security=nullptr;}
        AthSecurity::wipe(frame,sizeof(frame));AthSecurity::wipe(ethernet,sizeof(ethernet));
        AthSecurity::wipe(rfFrame,sizeof(rfFrame));
        AthSecurity::wipe(amsduFrame,sizeof(amsduFrame));
        forgetHardwareKeyState();
        rxHigh.continuationBytes=rxLow.continuationBytes=0;
        AthSecurity::wipe(rxHigh.continuation,sizeof(rxHigh.continuation));
        AthSecurity::wipe(rxLow.continuation,sizeof(rxLow.continuation));
    }
    bool stopDMA(bool coldReset=false)
    {
        dyn.reset();dynRetryAt=0;
        observation.interrupt();
        if(quarantined)return false;
        disableIRQ();
        consecutiveGTT=0;running=false;
        const bool idle=!armed||(accessible()&&wakeForService()&&ath_family_dma_stop(hal));
        const bool off=busMaster(false);
        if(!off||((coldReset||!idle)&&(!memoryOnly(this)||!ath_family_cold_stop(hal)))||
           (hal&&!ath_family_ccmp_tx(hal,nullptr,nullptr))){
            quarantined=armed;owner._recoveryUncertain=true;
            owner.setProperty("Ath9kRecoveryState","family-dma-stop-unverified");
            return false;
        }
        psWindow=false;armed=false;return true;
    }
    void fail(const char *reason,bool coldReset=false)
    {
        freezeTrace(reason);
        roamHolding=false;
        if(phase!=Ath9kRadioError||!error[0]){
            snprintf(error,sizeof(error),"%s",reason);
            failureRegister=hal?ath_family_last_failed_register(hal):0U;
            IOLog("Ath9kMac: %s, channel %u, register 0x%x\n",reason,unsigned(channel),failureRegister);
        }
        if(scan)++scanSerial;
        externalScanDone(Ath9kScanFailed);
        externalClose(4,reason);
        phase=Ath9kRadioError;retune=scan=false;reconnecting=Recovery::None;
        cancelTimer();
        if(stopDMA(coldReset))owner.setProperty("Ath9kRecoveryState","family-stopped-after-error");
        clearSoftware();
        AthSecurity::wipe(&profile,sizeof(profile));
        publish();
    }
    const char *runningState()const
    {
        switch(reconnecting){
        case Recovery::Health:return "family-health-reconnecting";
        case Recovery::IRQ:return "family-irq-reconnecting";
        case Recovery::Calibration:return "family-calibration-reconnecting";
        case Recovery::TX:return "family-tx-reconnecting";
        case Recovery::DMA:return "family-dma-reconnecting";
        case Recovery::Background:return "family-background-reconnecting";
        default:return "family-running";
        }
    }
    // Capture while DMA is still mapped. Only a relative TXDP position
    // leaves the driver. The snapshot never grants descriptor ownership.
    bool observeLegacyStall(unsigned ac,uint64_t t)
    {
        const auto &q=txQueues[ac];
        const auto &a=q.slots[q.head];
        auto &s=lastTXStall;
        s={};s.generation=owner._resetGeneration;s.queue=ac;s.members=a.members;
        s.ageMs=uint32_t(t-q.progressAt);s.backlog=txCount;s.control=a.control;
        s.linked=q.linkedPair;s.chains=q.chains;
        s.rate=a.descriptor.rates[0];s.stbc=a.descriptor.stbcSeries!=0;
        if(!armed||!running||!accessible()||!q.used||!a.members||a.members>q.used)return false;
        const unsigned base=ac*kTXDescriptorsPerQueue;
        const unsigned tail=base+q.index(a.members-1);
        const size_t offset=kTXDescriptor+tail*kDescriptorBytes+AthFamilyLegacyTxDoneOffset;
        uint32_t word=0;
        if(dma->readBytes(offset,&word,sizeof(word))!=sizeof(word))return false;
        const auto result=ath_family_tx_done(hal,word,nullptr);
        if(result==AthFamilyFault)return false;
        s.done=s.finalDone=result==AthFamilyComplete;
        // A DONE on the second tail is evidence only. It cannot release
        // either aggregate, supply the first BA or authorize a retry.
        if(s.linked&&q.chains==2){
            const unsigned last=base+q.index(q.used-1);
            const size_t end=kTXDescriptor+last*kDescriptorBytes+AthFamilyLegacyTxDoneOffset;
            if(dma->readBytes(end,&word,sizeof(word))!=sizeof(word))return false;
            const auto finalStatus=ath_family_tx_done(hal,word,nullptr);
            if(finalStatus==AthFamilyFault)return false;
            s.finalDone=finalStatus==AthFamilyComplete;
        }
        AthFamilyTXQueueState hardware={};
        if(!ath_family_legacy_tx_queue(hal,uint8_t(ac),&hardware))return false;
        s.valid=true;
        s.enabled=hardware.enabled;s.pending=hardware.pending;
        s.position=hardware.pointer?"outside":"zero";
        for(unsigned i=0;i<q.used;++i){
            if(hardware.pointer==txAddress[base+q.index(i)]){
                s.position=!i?"head":i+1==q.used?"tail":"middle";
                break;
            }
        }
        captureQueue(ac,t,true);
        // Radio feature fallback cannot repair a stopped MAC clock.
        if(queueFault.stoppedClock)return false;
        if(!authorizedLink||leaving||a.control||a.descriptor.noAck)return false;
        if(adaptiveLegacy){
            // Never penalize independent frames or a late, fully completed pair.
            if(!s.linked||legacySingleBatch||a.members<2||q.aggregates!=q.chains||
               (s.done&&s.finalDone&&!s.enabled&&!s.pending))return false;
            legacySingleBatch=true;
            legacyFallbackGeneration=s.generation;
            ++txAggregateDepthFallbacks;
            return true;
        }
        if(!shared9287)return false;
        // Change only the feature used by the stalled data chain.
        if(a.members>1&&!tx9287NoAMPDU){
            tx9287NoAMPDU=true;++txAggregateDepthFallbacks;
            return true;
        }
        if(s.stbc&&!tx9287NoSTBC){tx9287NoSTBC=true;return true;}
        return false;
    }
    void recoverRuntime(Recovery trigger,const char *reason,bool changedTX=false,bool stalled=false)
    {
        freezeTrace(reason);
        const auto t=now();
        const bool externalSession=external&&external->active;
        // Within the existing cooldown allow at most one further reset,
        // only on the generation whose previous TX recovery restored link,
        // and only if the next attempt can use a different TX policy.
        const bool extra=t<nextRuntimeRecovery&&(shared9287||adaptiveLegacy)&&trigger==Recovery::TX&&changedTX&&
            !externalSession&&!txExtraUsed&&txRecoveredGeneration&&
            txRecoveredGeneration==owner._resetGeneration;
        // A repeated data stall or a verified MAC hang may retry only
        // after complete teardown. Never back off on a PCI access fault,
        // untrusted descriptor, failed calibration or external session.
        const bool limited=t<nextRuntimeRecovery&&!extra;
        const bool deferred=limited&&!externalSession&&delayStep<2&&
            (stalled||trigger==Recovery::Health||(trigger==Recovery::DMA&&legacyReadShort));
        if(!authorizedLink||leaving||!owner._networkEnabled||owner._serviceStopping||!owner._devicePowerOn||
           (!externalSession&&!(profile.flags&Ath9kAutoReconnect))||(limited&&!deferred)){
            fail(reason,true);return;
        }
        txRecoveredGeneration=0;
        if(t>=nextRuntimeRecovery){txExtraUsed=false;delayStep=0;}
        if(extra){txExtraUsed=true;++txExtraRecoveries;}
        if(deferred){
            cancelTimer();
            if(!stopDMA(true)){fail(reason);return;}
            clearSoftware();
            if(!profile.ssidLength||quarantined||owner._recoveryUncertain){fail(reason);return;}
            const unsigned waitMs=delayStep++?8000U:2000U;
            phase=Ath9kPreparing;operationDeadline=0;scan=retune=false;
            retryDue=now()+waitMs;retryGeneration=owner._resetGeneration;reconnecting=trigger;
            owner.setProperty("Ath9kFamilyLastRetryReason",reason);
            owner.setProperty("Ath9kRecoveryState","family-recovery-wait");
            if(delay(waitMs))publish();
            return;
        }
        if(trigger==Recovery::Health)++healthRecoveryAttempts;
        else if(trigger==Recovery::IRQ)++irqRecoveryAttempts;
        else if(trigger==Recovery::TX)++txRecoveryAttempts;
        else if(trigger==Recovery::DMA)++dmaRecoveryAttempts;
        else if(trigger==Recovery::Calibration){
            ++calibrationRecoveryAttempts;
            calibrationRecoveryStartedMs=t;
        }
        nextRuntimeRecovery=t+kRuntimeRecoveryIntervalMs;
        cancelTimer();
        if(!stopDMA(true)){fail(reason);return;}
        if(externalSession){
            // A fresh SAE/EAP exchange belongs to the current authenticator.
            // Keep its control lease and report loss after DMA is safe.
            externalClose(4,reason);
            finishIdle();
            if(phase==Ath9kIdle)owner.setProperty("Ath9kRecoveryState","family-external-reauth-required");
            return;
        }
        phase=Ath9kIdle;operationDeadline=0;
        clearSoftware();
        if(phase==Ath9kIdle&&owner._devicePowerOn&&owner._networkEnabled&&!owner._serviceStopping&&profile.ssidLength){
            reconnecting=trigger;
            owner.setProperty("Ath9kRecoveryState",runningState());
            resumeProfile();
        }
        publish();
    }
    bool dmaFault(const char *reason)
    {
        dmaServiceFailure=reason;
        return false;
    }
    // The legacy ring carries completion in the descriptor itself. Before
    // decoding either direction, acquire the actual DMA backing, including
    // indirect mappings. Never sync the whole running ring back to the NIC.
    enum class LegacyRead:uint8_t { Pending, Deferred, Complete, Fault };
    LegacyRead readLegacyStatus(unsigned slot,const AthFamilyTXPlan *tx=nullptr)
    {
        const size_t offset=tx?kTXDescriptor+slot*kDescriptorBytes:slot*kDescriptorBytes;
        const size_t word=tx?size_t(AthFamilyLegacyTxDoneOffset):size_t(AthFamilyLegacyRxDoneOffset);
        uint32_t probe=0,image=0,confirm=0;
        const char *detail="done-word-changed";
        bool copied=false;legacyReadShort=false;
        for(unsigned attempt=0;attempt<kLegacySnapshotAttempts;++attempt){
            if(attempt)++(tx?txStatusReadRetries:rxStatusReadRetries);
            probe=image=confirm=0;
            copied=false;
            if(dma->readBytes(offset+word,&probe,sizeof(probe))!=sizeof(probe)){
                legacyReadShort=true;detail="done-read-short";break;
            }
            const auto progress=tx?ath_family_tx_done(hal,probe,nullptr):ath_family_rx_done(probe);
            if(progress==AthFamilyFault){detail="invalid-done-word";break;}
            if(progress==AthFamilyPending){
                if(!attempt)return LegacyRead::Pending;
                ++(tx?txStatusDeferred:rxStatusDeferred);
                return LegacyRead::Deferred;
            }
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            OSSynchronizeIO();
            if(dma->readBytes(offset,snapshot,kDescriptorBytes)!=kDescriptorBytes){
                legacyReadShort=true;detail="descriptor-read-short";break;
            }
            copied=true;
            memcpy(&image,snapshot+word,sizeof(image));
            OSSynchronizeIO();
            if(dma->readBytes(offset+word,&confirm,sizeof(confirm))!=sizeof(confirm)){
                legacyReadShort=true;detail="done-confirm-short";break;
            }
            if((tx?ath_family_tx_done(hal,image,nullptr):ath_family_rx_done(image))==AthFamilyFault||
               (tx?ath_family_tx_done(hal,confirm,nullptr):ath_family_rx_done(confirm))==AthFamilyFault){
                detail="invalid-done-word";break;
            }
            // Discard a torn image without consuming a frame, reporting
            // ACK, running rate feedback or releasing a slot.
            if(probe!=image||probe!=confirm){detail="done-word-changed";continue;}
            if(tx){
                const unsigned series=ath_family_legacy_tx_series(probe);
                if(series>=4||!tx->tries[series]){
                    // A tail still owned by the QCU may show intermediate
                    // fields. Only reject the series after the queue drains.
                    uint8_t ac=tx->ac;
                    const auto state=ath_family_tx_peek(hal,snapshot,&ac,nullptr);
                    if(state==AthFamilyPending){++txStatusBusy;return LegacyRead::Pending;}
                    if(state!=AthFamilyComplete){detail="queue-read-failed";break;}
                    detail="unprogrammed-final-series";
                    continue;
                }
            }
            if(attempt)++(tx?txStatusRecovered:rxStatusRecovered);
            return LegacyRead::Complete;
        }
        ++(tx?txStatusInvalidRecords:rxStatusInvalidRecords);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFault":"Ath9kFamilyRXStatusFault",detail);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFaultIndex":"Ath9kFamilyRXStatusFaultIndex",slot,32);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFaultDone":"Ath9kFamilyRXStatusFaultDone",probe,32);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFaultRecordRead":"Ath9kFamilyRXStatusFaultRecordRead",copied);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFaultRecordDone":"Ath9kFamilyRXStatusFaultRecordDone",image,32);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFaultConfirm":"Ath9kFamilyRXStatusFaultConfirm",confirm,32);
        owner.setProperty(tx?"Ath9kFamilyTXStatusFaultGeneration":"Ath9kFamilyRXStatusFaultGeneration",owner._resetGeneration,32);
        if(tx){
            uint32_t mask=0;
            for(unsigned i=0;i<4;++i)if(tx->tries[i])mask|=1U<<i;
            owner.setProperty("Ath9kFamilyTXStatusFaultSeriesMask",mask,32);
            owner.setProperty("Ath9kFamilyTXStatusFaultQueue",tx->ac,8);
            owner.setProperty("Ath9kFamilyTXStatusFaultNoACK",tx->noAck);
        }
        dmaFault(tx?"family-legacy-tx-status-invalid":"family-legacy-rx-status-invalid");
        return LegacyRead::Fault;
    }
    void serviceFailed(const char *fallback)
    {
        const auto *reason=dmaServiceFailure?dmaServiceFailure:fallback;
        owner.setProperty("Ath9kFamilyLastDMAServiceFailure",reason);
        if(dmaServiceFailure&&(board.enhanced||legacyReadShort)&&authorizedLink)recoverRuntime(Recovery::DMA,reason);
        else fail(reason);
    }
    bool mapSpan(size_t offset,size_t length,unsigned alignment,uint32_t &address)
    {
        if(!dma||!length||offset>=kTotalBytes||length>kTotalBytes-offset||
           !alignment||(alignment&(alignment-1)))return false;
        UInt64 pos=offset;IODMACommand::Segment32 span={};UInt32 count=1;
        if(dma->gen32IOVMSegments(&pos,&span,&count)!=kIOReturnSuccess||count!=1||
           !span.fIOVMAddr||(span.fIOVMAddr&(alignment-1))||span.fLength<length||
           uint64_t(span.fIOVMAddr)+length>0x100000000ULL)return false;
        address=span.fIOVMAddr;return true;
    }
    bool mapDMA()
    {
        memory=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,kTotalBytes,kBufferBytes);
        if(!memory||!memory->getBytesNoCopy()||memory->prepare()!=kIOReturnSuccess)return false;
        memoryPrepared=true;
        mapper=IOMapper::copyMapperForDevice(owner._pci);
        dma=IODMACommand::withSpecification(kIODMACommandOutputHost32,32,kBufferBytes,
                                            IODMACommand::kMapped,0,4,mapper);
        if(!dma||dma->setMemoryDescriptor(memory,false)!=kIOReturnSuccess||
           dma->prepare()!=kIOReturnSuccess)return false;
        dmaPrepared=true;
        auto *spans=mappedSpans;
        unsigned count=0;
        for(unsigned i=0;i<kRXSlots;++i){
            if(!mapSpan(kRXBuffers+i*kBufferBytes,kBufferBytes,kBufferBytes,rxAddress[i]))return false;
            spans[count++]=rxAddress[i];
        }
        const unsigned txSlots=kTXSlots;
        for(unsigned i=0;i<txSlots;++i){
            if(!mapSpan(kTXBuffer+i*kBufferBytes,kBufferBytes,kBufferBytes,txBufferAddress[i]))return false;
            spans[count++]=txBufferAddress[i];
        }
        if(!mapSpan(kStatusRing,kBufferBytes,kBufferBytes,statusAddress))return false;
        spans[count++]=statusAddress;
        uint32_t mciPage=0;
        if(!mapSpan(kMCIOffset,kBufferBytes,kBufferBytes,mciPage))return false;
        spans[count++]=mciPage;
        const auto pages=count;
        for(unsigned i=0;i<kLegacyRXSlots;++i){
            if(!mapSpan(i*kDescriptorBytes,kDescriptorBytes,kDescriptorBytes,descAddress[i]))return false;
            spans[count++]=descAddress[i];
        }
        for(unsigned i=0;i<txSlots;++i){
            if(!mapSpan(kTXDescriptor+i*kDescriptorBytes,kDescriptorBytes,kDescriptorBytes,txAddress[i]))return false;
            spans[count++]=txAddress[i];
        }
        // The descriptor pages contain many slots. Adjacent slots may
        // share a page, but no range may overlap another descriptor/buffer.
        for(unsigned i=0;i<count;++i){
            const uint64_t ilen=i<pages?kBufferBytes:kDescriptorBytes;
            for(unsigned j=0;j<i;++j){
                const uint64_t jlen=j<pages?kBufferBytes:kDescriptorBytes;
                if(uint64_t(spans[i])+ilen>spans[j]&&uint64_t(spans[j])+jlen>spans[i])return false;
            }
        }
        ath_family_set_gpm_transfer(hal,[](void *context,bool release,uint32_t off,uint8_t *bytes,unsigned n){
            auto *station=static_cast<Ath9kFamilyStation *>(context);
            uint8_t image[16]={};
            if(!station->dma||n!=(release?4U:16U)||off<256||off>512-n)return false;
            OSSynchronizeIO();
            if(release){
                memcpy(image,bytes,n);
                if(station->dma->writeBytes(kMCIOffset+off,image,n)!=n)return false;
            }else{
                if(station->dma->readBytes(kMCIOffset+off,image,n)!=n)return false;
                memcpy(bytes,image,n);
            }
            OSSynchronizeIO();
            return true;
        });
        const bool sharedAntenna=owner.getProperty("Ath9kBluetoothAntennaDiversity")==kOSBooleanTrue&&
            owner.getProperty("Ath9kBluetoothCoexistence")!=kOSBooleanTrue;
        const bool confirmed=owner.getProperty("Ath9kBluetoothWiringConfirmed")==kOSBooleanTrue;
        const bool diversity=ath_family_bt_wiring(hal,confirmed,sharedAntenna);
        owner.setProperty("Ath9kFamilyBTAntennaDiversity",diversity);
        owner.setProperty("Ath9kFamilyBTWiringConfirmed",confirmed);
        return ath_family_options(hal,owner.getProperty("Ath9kAntennaDiversity")==kOSBooleanTrue,
            owner.getProperty("Ath9kBluetoothCoexistence")==kOSBooleanTrue,mciPage,
            static_cast<uint8_t *>(memory->getBytesNoCopy())+kMCIOffset);
    }
    bool attachIRQ(int vector,bool msi)
    {
        if(msi)irq=IOInterruptEventSource::interruptEventSource(&owner,onIRQ,owner._pci,vector);
        else{
            ath_family_irq_line(hal,&irqLine);
            irq=IOFilterInterruptEventSource::filterInterruptEventSource(&owner,onIRQ,filterINTx,owner._pci,vector);
        }
        if(!irq)return false;
        irq->disable();
        if(owner._iqWorkLoop->addEventSource(irq)==kIOReturnSuccess)return true;
        irq->release();
        irq=nullptr;
        return false;
    }
    bool startIRQ()
    {
        // Prefer a filtered level vector on AR9485. Registration alone can
        // switch on MSI and bus mastering, so never probe it speculatively.
        // The primary filter runs outside the workloop gate. On parallel PCI
        // even reading the interrupt cause can race a register write. Service
        // these devices entirely under the gate and never register a filter.
        if(!owner._chip->pcie){
            if(!busMaster(false))return false;
            owner.setProperty("Ath9kFamilyIRQMode","polling-serialized-pci");
            return true;
        }
        const bool forcePolling=board.ar9485&&owner.getProperty("Ath9kAR9485ForcePolling")==kOSBooleanTrue;
        const bool allowMSI=!board.ar9485||owner.getProperty("Ath9kAR9485AllowMSI")==kOSBooleanTrue;
        if(forcePolling){
            if(!busMaster(false))return false;
            owner.setProperty("Ath9kFamilyIRQMode","polling-forced");
            return true;
        }
        int messageVector=-1,level=-1;
        UInt8 cap=0;
        // The upstream MAC setup uses the MSI-64 host-pending layout.
        const bool disableMSI=board.ar9565&&owner.getProperty("Ath9kAR9565DisableMSI")==kOSBooleanTrue;
        const uint16_t msiControl=!disableMSI&&allowMSI&&board.enhanced&&owner._chip->pcie&&
            owner._pci->findPCICapability(kIOPCIMSICapability,&cap)&&cap>=0x40&&cap<=0xf0&&!(cap&3U)?
            owner._pci->configRead16(cap+2):UINT16_MAX;
        const bool msi64=msiControl!=UINT16_MAX&&(msiControl&0x80U);
        for(int i=0;i<16;++i){
            int type=0;
            if(owner._pci->getInterruptType(i,&type)!=kIOReturnSuccess)break;
            if(type&kIOInterruptTypePCIMessaged){
                if(msi64&&messageVector<0)messageVector=i;
            }else if(type&kIOInterruptTypeLevel)level=i;
        }
        if(board.ar9485){
            const auto command=owner._pci->configRead16(kIOPCIConfigCommand);
            if(command==UINT16_MAX||(command&0x400U))level=-1;
            if(level>=0||(msiControl&1U))messageVector=-1;
        }
        bool msi=messageVector>=0;
        if(msi)irqAttached=attachIRQ(messageVector,true);
        if(!irqAttached&&level>=0&&(!msi||board.ar9565)){
            if(msi&&!busMaster(false))return false;
            msi=false;
            irqAttached=attachIRQ(level,false);
        }
        // Registering MSI can set BME. Clear it before any reset or DMA.
        if(!busMaster(false)||!ath_family_configure_msi(hal,irqAttached&&msi))return false;
        intx=irqAttached&&!msi;
        msi9485=board.ar9485&&irqAttached&&msi;
        owner.setProperty("Ath9kFamilyIRQMode",irqAttached?(msi?"msi":"intx"):
            board.ar9485?"polling-ar9485":board.ar9565?"polling-ar9565":"polling");
        return true;
    }
    const char *pollingPCIMSIError()
    {
        auto *pci=owner._pci;
        UInt8 cap=0;
        if(!pci->findPCICapability(kIOPCIMSICapability,&cap)){
            owner.removeProperty("Ath9kFamilyPCIMSIControl");
            owner.setProperty("Ath9kFamilyPCIMSIStatus","not-present");
            return msi9485?"family-pci-msi-absent":nullptr;
        }
        const uint16_t control=(cap>=0x40U&&!(cap&3U))?pci->configRead16(cap+2U):UINT16_MAX;
        owner.setProperty("Ath9kFamilyPCIMSIControl",control,16);
        if(control==UINT16_MAX){
            owner.setProperty("Ath9kFamilyPCIMSIStatus","unreadable");
            return "family-pci-msi-unreadable";
        }
        const bool enabled=(control&1U)!=0;
        owner.setProperty("Ath9kFamilyPCIMSIStatus",enabled?"enabled":"disabled");
        if(msi9485)return enabled&&(control&0x80U)?nullptr:"family-pci-msi-not-armed";
        return enabled?"family-pci-msi-enabled":nullptr;
    }

    // Ath9kFamilyRadio.inl
    void masksFor(const char *locale,uint64_t &receive,uint64_t &transmit) const;
    void refreshMasks(){masksFor(country,rxMask,txMask);}
    bool supportsHT(unsigned ch)const{return ch>Ath9kChannels2GHz?board.ht5GHz:board.ht;}
    bool supportsHT40(unsigned ch)const{return ch>Ath9kChannels2GHz?board.ht40_5GHz:board.ht40;}
    Regulatory::Decision joinPermission(const char *locale,const Ath9k::ChannelSpec &spec,unsigned power,
            const uint8_t *bssid,const uint8_t *ssid,unsigned length)const;
    Regulatory::Decision permission(const char *locale,const Ath9k::ChannelSpec &spec,unsigned power)const;
    static int8_t requestedSecondary(uint32_t flags);
    bool armReceive(bool listenOnly);
    bool startDeliveryIRQ();
    const char *tune(uint8_t next,bool stationRequested,bool preserve=false);

    // Ath9kFamilyRX.inl
    bool recycleLegacy(unsigned complete);
    AthFamilyResult edmaRXProgress(size_t buffer);
    bool drain(RxQueue &queue,bool high,unsigned budget,uint64_t deadlineUs=0);
    bool receiveDMA(RxQueue &queue,size_t offset,const AthFamilyRX &rx,bool lost);

    // Ath9kFamilyTX.inl
    uint16_t &queuedIndex(unsigned offset){return txOrder[(txHead+offset)%kQueueSize];}
    const QueuedTX &queuedTX(unsigned offset=0)const{return pending[txOrder[(txHead+offset)%kQueueSize]];}
    QueuedTX &queuedTX(unsigned offset=0){return pending[queuedIndex(offset)];}
    bool queueFrame(const uint8_t *bytes,size_t n,bool management,bool authorize=false,bool eapol=false,
                    bool leave=false,bool hardwareCCMP=false);

    // Ath9kFamilyConnection.inl
    void securityLost(Ath9kSecuritySession &sec,uint64_t t,const char *reason);
    void cancelTXAuthorization();
    bool eapol(const uint8_t *bytes,size_t n,uint64_t t);
    void reportTKIPMICFailure(Ath9kSecuritySession &sec,uint64_t t);

    // Ath9kFamilyRX.inl
    void deliverEthernet(const uint8_t *bytes,size_t length);
    bool blockAckReady()const;
    static void deliverReordered(void *context,const uint8_t *p,size_t n,const Ath9k::RXReorder::CryptoTag &tag);
    bool peerHTAction(const uint8_t *p,size_t n);
    bool receiveBlockAckAction(const uint8_t *p,size_t n,uint64_t t);
    bool receiveBlockAckRequest(const uint8_t *p,size_t n,uint64_t t);
    bool receive(const uint8_t *p,size_t n,const AthFamilyRX &rx,uint64_t t);
    bool receiveOrderedData(const uint8_t *p,size_t n,uint64_t t,const Ath9k::RXReorder::CryptoTag &tag);

    // Ath9kFamilyConnection.inl
    bool stationPowerReady();
    bool prepareChannelSwitch(uint8_t target,uint64_t due,bool quiet,uint8_t targetPower=255);
    bool announceSwitch(uint8_t target,uint8_t count,bool quiet,uint8_t cap,uint64_t t);
    bool switchAction(const uint8_t *p,size_t n,uint64_t t,bool verified);
    bool cancelSwitch(uint64_t t);
    void followChannelSwitch(uint64_t t);
    bool reviewRoam(uint64_t t);

    // Ath9kFamilyRX.inl
    void serviceBATimers(uint64_t t);
    bool serviceRXBlockAck(uint64_t t,uint64_t deadlineUs=0);

    // Ath9kFamilyRadio.inl
    bool serviceCoexistence(uint64_t t);

    // Ath9kFamilyTX.inl
    bool readEDMATXStatus(size_t offset,uint8_t &ac,bool &ready);
    bool harvest(uint64_t t);
    bool retryBlockAckReady(unsigned tid) const;
    bool retryTXMember(uint8_t ac,unsigned index,const ActiveTX &slot);
    void endTXBlockAck(unsigned tid,uint64_t t);
    bool queueBAR(const TXQueue &queue,const ActiveTX &completed,uint16_t sequence);
    bool completeAggregate(uint8_t ac,const TXQueue &queue,const AthFamilyTX &feedback,
                           bool transport,unsigned &acknowledged,uint64_t t);
    bool updateEDCA(bool &ready);
    static unsigned aggregateTID(const QueuedTX &tx);
    void prependTX(const uint8_t *bytes,size_t length,bool management);
    void requestTXBlockAck(uint64_t t);
    uint16_t txWindowStart(const TXQueue &queue,unsigned tid,uint16_t sequence) const;
    uint8_t txCategory(const QueuedTX &tx)const;
    bool txWindowReady(const QueuedTX &tx,uint8_t ac,unsigned tid,uint16_t &start)const;
    bool scheduleUnblockedTX();
    bool largeReceiveWindow()const{
        return board.enhanced||owner.getProperty("Ath9kFamilyLargeRX")!=kOSBooleanFalse;
    }
    unsigned aggregateLimit(unsigned tid)const;
    bool eligibleSubframe(const QueuedTX &tx,const QueuedTX &first,unsigned tid,
                          uint16_t start,unsigned &nextDistance)const;
    uint16_t queuedAggregateBytes(uint8_t ac,unsigned tid,uint16_t start)const;
    bool protectHT()const;
    unsigned htExchangeOverhead(bool aggregate)const;
    unsigned aggregateRateCount(const ActiveTX &tx,uint16_t bytes,unsigned txop,unsigned segmentUs) const;
    void recordTXChain(TXQueue &queue,unsigned descriptors,uint64_t t);
    struct BuiltAggregate {
        unsigned sent=0,total=0;
        bool limited=false,retry=false,trimmed=false,capped=false;
        unsigned fullBytes=0,candidateBytes=0;
    };
    AggregateResult buildAggregate(uint8_t ac,unsigned tid,uint16_t windowStart,ActiveTX common,
                                   unsigned skip,BuiltAggregate &out);
    AggregateResult publishAggregate(uint8_t ac,unsigned tid,uint16_t windowStart,const ActiveTX &common,
                                     uint64_t t);
    void prepareTXAMSDU(unsigned tid);
    bool protectQueuedData(QueuedTX &tx);
    bool protectQueuedManagement(QueuedTX &tx);
    bool submit(uint64_t t,bool refill=false);
    bool planTX(const QueuedTX &tx,uint8_t ac,ActiveTX &active,uint64_t t,uint16_t aggregateBytes);
    bool writeTX(const QueuedTX &tx,unsigned slot,const ActiveTX &active);
    void countPublishedTX(const ActiveTX &active,uint64_t t);
    bool publishTX(const QueuedTX &tx,uint8_t ac,unsigned slot,const ActiveTX &active,uint64_t t);

    // Ath9kFamilyConnection.inl
    bool hardwareTXRequested()const;
    bool hardwareTXReady()const;
    void forgetHardwareKeyState();
    const Ath9k::CCMP::Key &rxKey(unsigned index)const;
    bool matchingHardwareRXKey(const Ath9k::RXReorder::CryptoTag &tag)const;
    bool hardwareRXRequested()const;
    bool updateHardwareRX(bool authorized);
    bool updateHardwareTX(bool authorized);

    // Ath9kFamilyPower.inl
    bool wakeForService();
    void triggerFailed(uint64_t t){
        uapsdPolicy.failedAt(t);
        if(uapsdPolicy.suspended)++uapsdFallbacks;
        deferPower(t);
    }
    void deferPower(uint64_t t){
        if(psLosses<5)++psLosses;
        psRetryAt=t+(500ULL<<psLosses);
        ++powerDeferred;
    }
    bool servicePower(uint64_t t);

    // Ath9kFamilyRadio.inl
    bool trainPAPRD(uint64_t t);

    // Ath9kFamilyConnection.inl
    bool service();

    // Ath9kFamilyBackground.inl
    bool backgroundBlocksData()const;
    IOReturn startBackground(const Ath9kControlRequest &q,uint64_t selection=0);
    bool queuePowerNotice(bool sleeping,uint64_t t);
    void finishBackground();
    bool backgroundFailure(const char *reason);
    bool serviceBackground(uint64_t t);

    // Ath9kFamilyRadio.inl
    bool noiseFloorTimeout(uint64_t t,bool measuring);
    bool serviceNoiseFloor(uint64_t t);
    bool serviceCalibration(uint64_t t);
    bool stationReady() const {
        return calibrated||(shared9287&&running&&armed&&configured&&!scan&&
            cal9287Generation==owner._resetGeneration&&cal9287.iqDeferred);
    }
    bool serviceHealth(uint64_t t)
    {
        if(!running||!authorizedLink||!stationReady()||!acking||!owner._networkEnabled||
           leaving||scan||retune||csaPending||csaResuming||csaQuiet||background.phase!=Visit::None||
           psWindow||ps.blocksData()||surveyMode!=AthSurveyOff||phase!=Ath9kConnected){
            health.reset();return true;
        }
        const auto acknowledged=txDone>=txErrors?txDone-txErrors:0;
        const bool checkBA=missingBAStreak>=3&&t>=txBAHealthAfter;
        if(!health.due(t,rxDescriptors,acknowledged)&&!checkBA)return true;
        if(checkBA){++txBAHealthChecks;missingBAStreak=0;txBAHealthAfter=t+1000;}
        ++healthChecks;
        const int alive=ath_family_check_alive(hal);
        if(alive<0){
            lastHealthFault="family-health-mmio";
            fail(lastHealthFault,true);return false;
        }
        if(!alive){
            ++macHangs;lastHealthFault="family-mac-hang";
        }else if(!checkBA&&health.inactive(t,rxDescriptors,acknowledged)){
            ++rxInactive;lastHealthFault="family-rx-inactive";
            // Don't force a permanent stop for radio silence during cooldown.
            if(t<nextRuntimeRecovery){health.reset();return true;}
        }else return true;
        health.reset();
        recoverRuntime(Recovery::Health,lastHealthFault);
        return false;
    }
    void tick()
    {
        if(!owner._devicePowerOn||owner._serviceStopping)return;
        if(rxWindowPeak)trimWindows(now(),false);
        if(retryDue){
            const auto current=now();
            if(!owner._networkEnabled||owner._resetGeneration!=retryGeneration||armed||running||
               quarantined||owner._recoveryUncertain||!memoryOnly(this)||!profile.ssidLength||
               !(profile.flags&Ath9kAutoReconnect)||(external&&external->active)){
                fail("family-retry-state-invalid");return;
            }
            if(current<retryDue){(void)delay(unsigned(retryDue-current));return;}
            retryDue=0;++delayedAttempts;
            if(reconnecting==Recovery::TX)++txRecoveryAttempts;
            else if(reconnecting==Recovery::DMA)++dmaRecoveryAttempts;
            else ++healthRecoveryAttempts;
            nextRuntimeRecovery=current+kRuntimeRecoveryIntervalMs;
            phase=Ath9kIdle;
            owner.setProperty("Ath9kRecoveryState",runningState());
            resumeProfile();publish();return;
        }
        if(!wakeForService()){fail("family-power-wake");return;}
        auto t=now();
        if(quarantined||owner._recoveryUncertain){fail("family-power-cycle-required");return;}
        if(running&&stopDFS(t))return;
        if(roamHolding&&t>=roamHoldDeadline){
            roamHolding=false;
            link(authorizedLink);
        }
        if(leaving&&t>=leaveDeadline){finishIdle();return;}
        if(csaResuming&&t>=csaResumeDeadline){
            fail("family-channel-switch-resume-timeout");
            return;
        }
        if(csaPending&&t>=csaDeadline){
            followChannelSwitch(t);
            if(!retune)return;
        }
        if(scan&&running&&observation.state==Ath9k::DFSClient::Observation::Listening&&t<stageAt){
            observation.tick(channel,owner._resetGeneration,t,!scanTX&&surveyMode==AthSurveyRadar);
            if(observation.state!=Ath9k::DFSClient::Observation::Listening)stageAt=t;
        }
        if(scan&&running&&t>=stageAt){
            if(!serviceIRQ(false))return;
            dmaServiceFailure=nullptr;
            // Pending completions still belong to this channel. Consume at
            // most one ring's worth per queue before the reset discards them.
            if(!drain(rxHigh,true,rxHigh.count)||!drain(rxLow,false,rxLow.count)){
                fail(dmaServiceFailure?dmaServiceFailure:"family-scan-rx-drain");return;
            }
            if(!running)return;
            observation.tick(channel,owner._resetGeneration,now(),!scanTX&&surveyMode==AthSurveyRadar);
            scanCompletedMask|=Ath9kChannelBit(channel);
            retune=true;
        }
        if(retune){
            if(scan&&!scanRemaining){
                externalScanDone(Ath9kScanComplete);
                finishIdle();return;
            }
            retune=false;
            auto next=uint8_t(profile.channel);
            if(scan){
                next=Ath9kChannelAt(unsigned(__builtin_ctzll(scanRemaining)));
                scanRemaining&=~Ath9kChannelBit(next);
            }
            if(const char *reason=tune(next,!scan)){
                fail(reason,ath_family_last_failed_register(hal)!=0);
                return;
            }
            t=now();
        }
        if(!running)return;
        if(!scan)station.honorComeback(operationDeadline);
        if(operationDeadline&&t>=operationDeadline){
            if(secondary&&!scan&&!(external&&external->active)){
                forceHT20=true;retune=true;phase=Ath9kPreparing;operationDeadline=t+kConnectMs;
                (void)delay(1);return;
            }
            fail(scan?"family-scan-deadline":"family-association-timeout");return;
        }
        if(!csaQuiet&&!serviceCalibration(t))return;
        if((!irqEnabled||t-lastIRQAt>=1000)&&!serviceIRQ(false))return;
        if(!service()){serviceFailed("family-rx-tx-service");return;}
        if(!running||retune)return;
        if(!serviceHealth(now()))return;
        if(psWindow)return;
        if(!csaQuiet&&!ps.blocksData()&&!serviceBackground(t))return;
        // IRQ plus watchdog polling. Legacy setups that do not deliver
        // interrupts can progress without touching any private Apple API.
        if(t-lastIRQAt>=1000){
            const bool activity=rxDescriptors>rxSnapshot||(board.ar9485&&txDone>txSnapshot);
            if(irqEnabled&&activity&&handledCallbacks==irqSnapshot&&
               !fallbackToPolling("polling-after-no-interrupts")){fail("family-irq-mask");return;}
            lastIRQAt=t;irqSnapshot=handledCallbacks;rxSnapshot=rxDescriptors;txSnapshot=txDone;publish();
        }
        if(leaving&&t>=leaveDeadline){finishIdle();return;}
        scheduleRXContinuation();
        if(running&&!timerDueUs)(void)delay(pollInterval(now()));
    }

    // Ath9kFamilyConnection.inl
    void finishIdle(bool keepProfile=false);
    void resumeProfile();
    void disconnect(uint16_t reason=kDataReason,bool keepMICReport=false);
public:
    explicit Ath9kFamilyStation(Ath9kPCIDevice &d):owner(d){
        for(unsigned i=0;i<kQueueSize;++i)txOrder[i]=uint16_t(i);
    }
    static void *operator new(size_t n) noexcept{return IOMalloc(n);}
    static void operator delete(void *p) noexcept{if(p)IOFree(p,sizeof(Ath9kFamilyStation));}
    static unsigned linkASPM(IOPCIDevice *pci,bool *clockPM=nullptr)
    {
        if(clockPM)*clockPM=false;
        UInt8 cap=0;
        if(!pci||!pci->findPCICapability(kIOPCIPCIExpressCapability,&cap)||
           cap<0x40||cap>0xec||(cap&3U))return 0xff;
        const auto control=pci->configRead16(cap+0x10U);
        const auto capabilities=pci->configRead32(cap+0x0cU);
        const unsigned enabled=control&3U;
        if(control==0xffffU||!capabilities||capabilities==UINT32_MAX||
           (enabled&~(capabilities>>10)))return 0xff;
        if(clockPM)*clockPM=(capabilities&(1U<<18))&&(control&(1U<<8));
        return enabled;
    }
    void refreshASPM()
    {
        if(!owner._chip->pcie)return;
        auto *pci=owner._pci;
        IOPCIDevice *bridge=nullptr;
        IOService *provider=pci->getProvider();
        for(unsigned i=0;provider&&i<2;++i){
            bridge=OSDynamicCast(IOPCIDevice,provider);
            if(bridge)break;
            provider=provider->getProvider();
        }
        bool clockPM=false;
        const auto local=linkASPM(pci,&clockPM),upstream=linkASPM(bridge);
        const bool conflict=owner._chip->macVersion==0xc0&&(local||upstream)&&
            owner.getProperty("Ath9kBluetoothCoexistence")==kOSBooleanTrue;
        // Unknown capability is unsafe for this BT scheme too. Preserve
        // actual link reporting separately from the HAL power policy.
        ath_family_bt_block(hal,conflict);
        owner.setProperty("Ath9kFamilyBTBlockedByASPM",conflict);
        owner.setProperty("Ath9kFamilyASPMLinkActive",bool(local&&local<=3&&local==upstream));
        const bool enabled=local&&local<=3&&local==upstream&&!conflict;
        const auto latency=enabled&&owner._chip->deviceID==0x0034?pci->configRead32(0x70cU):0U;
        const bool kiwi=owner._chip->deviceID==0x002e&&enabled&&(local&2U)&&clockPM;
        const bool clkreq=kiwi&&owner.getProperty("Ath9kKiwiCLKREQ")==kOSBooleanTrue;
        const bool awow=kiwi&&owner.getProperty("Ath9kKiwiAWOW")==kOSBooleanTrue;
        owner.setProperty("Ath9kFamilyClockPM",clockPM);
        owner.setProperty("Ath9kFamilyKiwiEligible",kiwi);
        ath_family_kiwi(hal,clkreq,awow);
        ath_family_aspm(hal,enabled,latency);
        owner.setProperty("Ath9kFamilyASPMEndpoint",local,8);
        owner.setProperty("Ath9kFamilyASPMBridge",upstream,8);
        owner.setProperty("Ath9kFamilyASPMEnabled",enabled);
        owner.setProperty("Ath9kFamilyASPMConflict",conflict);
    }
    bool start()
    {
        traceLive=owner.getProperty("Ath9kLiveTrace")==kOSBooleanTrue;
        adaptiveChains=owner._chip->deviceID==0x0030&&owner.getProperty("Ath9kAdaptiveTXChains")==kOSBooleanTrue;
        individualBAR=owner.getProperty("Ath9kIndividualBAR")!=kOSBooleanFalse;
        preserveSeries=owner.getProperty("Ath9kPreserveTXSeries")!=kOSBooleanFalse;
        auto *pci=owner._pci;
        const auto command=pci->configRead16(kIOPCIConfigCommand);
        const auto bar0=pci->configRead32(kIOPCIConfigBaseAddress0);
        const auto subvendor=pci->configRead16(kIOPCIConfigSubSystemVendorID);
        const auto subsystem=pci->configRead16(kIOPCIConfigSubSystemID);
        char pciSubsystem[10];
        snprintf(pciSubsystem,sizeof(pciSubsystem),"%04x:%04x",unsigned(subvendor),unsigned(subsystem));
        owner.setProperty("Ath9kFamilyPCISubsystem",pciSubsystem);
        if(command==0xffffU||!bar0||bar0==UINT32_MAX||(bar0&1U))return false;
        owner._previousPCIMemoryEnable=(command&2U)!=0;
        owner._restorePCIMemory=!owner._previousPCIMemoryEnable;
        if(!busMaster(false))return false;
        pci->setMemoryEnable(true);
        bar=pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0,kIOMapAnywhere);
        if(!bar||bar->getLength()<0x10000U||!memoryOnly(this))return false;
        const AthFamilyBus bus{this,mmioRead,mmioWrite,memoryOnly};
        hal=ath_family_create(&bus);
        if(!hal)return false;
        refreshASPM();
        const auto rev=Ath9k::stationRevisionRange(*owner._chip);
        wowOEM=ath_family_oem(owner._chip->deviceID,subvendor,subsystem)&OEM_WOW;
        owner.setProperty("Ath9kFamilyWoWOEM",wowOEM);
        const auto err=ath_family_attach(hal,owner._chip->vendorID,owner._chip->deviceID,
            subvendor,subsystem,owner._chip->macVersion,rev.minimum,rev.maximum,
            owner._chip->pcie,&board);
        owner.setProperty("Ath9kFamilyHALAttachResult",static_cast<UInt64>(uint32_t(err)),32);
        owner.setProperty("Ath9kFamilyHALAttachErrno",unsigned(-err),32);
        owner.setProperty("Ath9kFamilyCalibrationStorage",ath_family_calibration_storage(hal));
        if(err||(!board.band2GHz&&!board.band5GHz)||unsigned(board.rxHigh)+board.rxLow>kRXSlots||!ath_family_cold_stop(hal)){
            IOLog("Ath9kMac: %s HAL attach/idle failed (%d), register 0x%x\n",
                  owner._chip->name,err,ath_family_last_failed_register(hal));
            publish();return false;
        }
        shared9287=Ath9k::ar9287Station(owner._chip);
        const auto id=owner._chip->deviceID;
        adaptiveLegacy=!board.enhanced&&!shared9287&&
            (id==0x0023||id==0x0024||id==0x0027||id==0x0029||id==0x002a||id==0x002b);
        if(shared9287){
            if(board.enhanced||board.band5GHz||!ath_family_9287_image(hal,image9287,Ath9k::AR9287EEPROM::kLayoutWords)||
               Ath9k::AR9287Calibration::decode(image9287,Ath9k::AR9287EEPROM::kLayoutWords,false,owner._boardCalibration)
                    !=Ath9k::AR9287Calibration::DecodeStatus::OK||
               board.domain!=owner._boardCalibration.regulatoryDomain[0])return false;
            owner.setProperty("Ath9kFamilyAR9287OpenLoop",owner._boardCalibration.openLoop);
        }
        memcpy(owner._macAddress,board.mac,6);
        owner.setProperty("Ath9kMACVersion",board.macVersion,16);
        owner.setProperty("Ath9kMACRevision",board.revision,8);
        owner.setProperty("Ath9kEEPROMRegDomain0",board.domain,16);
        owner.setProperty("Ath9kEEPROMStatus","validated");
        owner.setProperty("Ath9kFamilyDMAFormat",board.enhanced?"edma":"legacy");
        owner.setProperty("Ath9kFamilyRXChainMask",board.rxChains,8);
        owner.setProperty("Ath9kFamilyTXChainMask",board.txChains,8);
        owner.setProperty("Ath9kFamilyEDMARXHigh",board.rxHigh,8);
        owner.setProperty("Ath9kFamilyEDMARXLow",board.rxLow,8);
        owner.setProperty("Ath9kFamily5GHzPresent",board.band5GHz);
        owner.setProperty("Ath9kFamilyCUSRXConfigured",board.cusRX);
        owner.setProperty("Ath9kFamilyOEMFlags",board.oemFlags,16);
        proactiveRoam=owner.getProperty("Ath9kProactiveRoam")==kOSBooleanTrue;
        dynRequested=owner.getProperty("Ath9kDynAck")==kOSBooleanTrue;
        owner.setProperty("Ath9kFamilyPLLPowerSave",board.pllPowerSave);
        owner.setProperty("Ath9kFamilyHT20Supported",board.ht||board.ht5GHz);
        owner.setProperty("Ath9kFamilyHT40Supported",board.ht40||board.ht40_5GHz);
        configuredAggregateDepth=(board.ht||board.ht5GHz)?(shared9287?1U:kTXAggregateDepth):0U;
        if(board.ar9485){
            if(!owner.getProperty("Ath9kNativeRX"))owner.setProperty("Ath9kNativeRX",false);
            const auto *depth=OSDynamicCast(OSNumber,owner.getProperty("Ath9kAR9485TXAggregateDepth"));
            if(depth&&depth->unsigned32BitValue()==2)ar9485AggregateDepth=2;
            if(configuredAggregateDepth)configuredAggregateDepth=ar9485AggregateDepth;
            boardHardwareTX=owner.getProperty("Ath9kAR9485HardwareCCMPTX")==kOSBooleanTrue;
            boardHardwareRX=owner.getProperty("Ath9kAR9485HardwareCCMPRX")==kOSBooleanTrue;
        }else if(board.ar9565){
            boardHardwareTX=owner.getProperty("Ath9kAR9565HardwareCCMPTX")==kOSBooleanTrue;
            boardHardwareRX=owner.getProperty("Ath9kAR9565HardwareCCMPRX")==kOSBooleanTrue;
        }
        if(!board.ar9485&&!board.ar9565){
            boardHardwareTX=owner.getProperty("Ath9kFamilyHardwareCCMPTX")==kOSBooleanTrue;
            boardHardwareRX=board.ccmpRX&&owner.getProperty("Ath9kFamilyHardwareCCMPRX")==kOSBooleanTrue;
        }
        if(!mapDMA()||!ath_family_paprd_request(hal,owner.getProperty("Ath9kPAPRD")==kOSBooleanTrue)||!startIRQ()){
            IOLog("Ath9kMac: %s DMA mapping/interrupt setup failed\n",owner._chip->name);
            return false;
        }
        timer=IOTimerEventSource::timerEventSource(&owner,onTimer);
        if(!timer||owner._iqWorkLoop->addEventSource(timer)!=kIOReturnSuccess)return false;
        timerAttached=true;
        refreshMasks();
        if(!board.band2GHz)channel=rxMask?Ath9kChannelAt(unsigned(__builtin_ctzll(rxMask))):0;
        publish();
        owner.setProperty("Ath9kRecoveryState","family-ready");
        return true;
    }
    void shutdown()
    {
        roamHolding=false;
        reconnecting=Recovery::None;
        cancelTimer();
        (void)stopDMA();clearSoftware();
        AthSecurity::wipe(&profile,sizeof(profile));publish();
    }
    ~Ath9kFamilyStation()
    {
        if(timer){
            if(timerAttached)owner._iqWorkLoop->removeEventSource(timer);
            timer->release();
        }
        if(irq){
            if(irqAttached)owner._iqWorkLoop->removeEventSource(irq);
            irq->release();
        }
        ath_family_destroy(hal);
        delete external;
        if(bar)bar->release();
        if(quarantined)return; // Never free an IOVA still potentially owned by the NIC.
        if(dma){
            if(dmaPrepared)dma->complete();
            dma->clearMemoryDescriptor(false);dma->release();
        }
        if(memory){
            if(memoryPrepared)memory->complete();
            memory->release();
        }
        if(mapper)mapper->release();
    }

    // Ath9kFamilyPower.inl
    void power(bool on);
    IOReturn network(void *bytes,void *length,void *enable)
    {
        if(enable){
            const bool requested=*static_cast<bool *>(enable);
            if(requested==owner._networkEnabled)return kIOReturnSuccess;
            owner._networkEnabled=requested;
            if(requested)resumeProfile();
            else if(phase!=Ath9kSleeping)finishIdle(!leaving&&(profile.flags&Ath9kAutoReconnect));
            return kIOReturnSuccess;
        }
        if(!owner._networkEnabled||!running||!authorizedLink||retune||csaQuiet||leaving||backgroundBlocksData()||
           !bytes||!length||txCount>=kPendingLimit-2)
            return kIOReturnNoResources;
        if(ps.enabled){
            ps.activity(now());
            if(ps.blocksData()){
                ps.exitNeeded=true;
                if(!servicing)(void)delay(1);
                return kIOReturnNoResources;
            }
        }
        const auto ethernetLength=*static_cast<size_t *>(length);
        const auto n=station.encapsulate(static_cast<const uint8_t *>(bytes),ethernetLength,frame,sizeof(frame));
        if(!n)return kIOReturnBadArgument;
        if(!queueFrame(frame,n,false))return kIOReturnNoResources;
        auto &queued=queuedTX(txCount-1);
        queued.needsCCMP=security!=nullptr;
        queued.mergeable=station.config.amsduEnabled&&station.htActive&&aggregateTID(queued)<8;
        if(!queued.mergeable&&!protectQueuedData(queued)){
            --txCount;
            return kIOReturnBadArgument;
        }
        ++ethernetTX;ethernetTXBytes+=ethernetLength;
        measureIdleTXBacklog(!txInFlight);
        if(!servicing){
            const auto tid=aggregateTID(queuedTX(txCount-1));
            const auto ac=Ath9k::WMM::category(tid);
            const bool batch=txInFlight&&tid<8&&txCount<aggregateLimit(tid)&&
                (ac==Ath9k::WMM::BE||ac==Ath9k::WMM::BK)&&blockAck.transmit(tid).active;
            // Keep bulk packets together until the next completion or poll.
            if(!batch&&!service())serviceFailed("family-output-dma");
            else if(usesTrafficPolling()&&running&&authorizedLink){
                scheduleRXContinuation();
                if(running&&(txInFlight||txCount)){
                    const auto due=workClockUs()+kTrafficPollMs*1000U;
                    if(!timerDueUs||timerDueUs>due)(void)delay(kTrafficPollMs);
                }
            }
        }
        return kIOReturnSuccess;
    }
    IOReturn linkInfo(Ath9kLinkInfo &info) const
    {
        if(!running||!authorizedLink||leaving||station.phase!=Station::Phase::Associated||
           (security&&(!security->authorized||security->pairRekey)))return kIOReturnNotReady;
        info.channel=station.config.channel;
        info.channelWidthMHz=station.config.secondary&&station.ht40Active?40:20;
        info.rxRateKbps=linkRXRateKbps;info.txRateKbps=linkTXRateKbps;
        memcpy(info.bssid,station.config.bssid,sizeof(info.bssid));
        return kIOReturnSuccess;
    }
    IOReturn request(uint32_t selector,const Ath9kControlRequest &q,Ath9kControlReply &out)
    {
        if(selector>Ath9kCancelScan||q.version!=ATH9K_CONTROL_ABI||q.size!=sizeof(q))return kIOReturnBadArgument;
        const int page=Ath9kReadScanPage(&q,selector,owner._resetGeneration,scanSerial,serial,country);
        if(page<0)return page==-2?kIOReturnNotReady:kIOReturnBadArgument;
        if(selector!=Ath9kGetStatus){
            if(q.expectedGeneration&&q.expectedGeneration!=owner._resetGeneration)return kIOReturnNotReady;
            if(selector==Ath9kDisconnect||selector==Ath9kForget){
                if(phase==Ath9kSleeping)AthSecurity::wipe(&profile,sizeof(profile));
                else if(!quarantined)disconnect();
            }else if(selector==Ath9kCancelScan){
                if(scan)finishIdle();
                else if(background.phase!=Visit::None)background.cancel=true;
            }else if(selector==Ath9kScan&&(q.flags&Ath9kScanBackground)){
                const auto result=startBackground(q);
                if(result!=kIOReturnSuccess)return result;
            }else{
                if(!owner._devicePowerOn||quarantined||owner._recoveryUncertain)return kIOReturnNotReady;
                if(external&&external->active)return kIOReturnBusy;
                const bool roam=running&&authorizedLink&&selector==Ath9kConnect;
                if((running&&!roam)||retune||csaPending||leaving||background.phase!=Visit::None)
                    return kIOReturnBusy;
                const char selected[3]={q.country[0]?q.country[0]:country[0],q.country[1]?q.country[1]:country[1],0};
                if(!Regulatory::country(selected))return kIOReturnBadArgument;
                if(selector==Ath9kConnect){
                    if(!owner._networkEnabled)return kIOReturnNotReady;
                    if(!Discovery::validProfile(q,board.band5GHz))return kIOReturnBadArgument;
                    if(cache.provisional(q.bssid,now()))return kIOReturnNotReady;
                    if(roam&&(memcmp(selected,country,2)||q.security!=profile.security||
                       q.ssidLength!=profile.ssidLength||memcmp(q.ssid,profile.ssid,q.ssidLength)))return kIOReturnBusy;
                    if(((q.flags&Ath9kPowerSave)&&!powerSupported())||
                       ((q.flags&Ath9kTXAMSDU)&&(!txAMSDUSupported()||!(q.flags&Ath9kHT20))))
                        return kIOReturnUnsupported;
                    if((q.flags&Ath9kHardwareCCMP)&&q.security!=Ath9kWPA2PSK)
                        return kIOReturnUnsupported;
                    if(requestedSecondary(q.flags)&&!supportsHT40(q.channel))return kIOReturnUnsupported;
                    if((q.flags&Ath9kHT20)&&!supportsHT(q.channel))return kIOReturnUnsupported;
                    const Ath9k::ChannelSpec spec{uint8_t(q.channel),requestedSecondary(q.flags)};
                    if(Ath9kChannelIsDFS(q.channel)&&(q.flags&Ath9kPowerSave))return kIOReturnUnsupported;
                    if(joinPermission(selected,spec,q.powerLimitTwiceDb,q.bssid,q.ssid,q.ssidLength).result!=Regulatory::Result::Ready)
                        return kIOReturnNotPermitted;
                    if(roam){++roamCount;beginRoamHold(now());}
                    requestedStationPower=q.powerLimitTwiceDb;powerSources=0;
                    resumePending=false;profile=q;scan=forceHT20=joinPowerRetried=false;retune=true;
                    operationDeadline=now()+kConnectMs;
                }else if(selector==Ath9kScan){
                    if(q.flags&~uint32_t(Ath9kScanActive|Ath9kScanInclude5GHz))return kIOReturnUnsupported;
                    if(q.ssidLength>32||(q.channel&&!Ath9kChannelBit(q.channel)))return kIOReturnBadArgument;
                    uint64_t receive=0,transmit=0;
                    masksFor(selected,receive,transmit);
                    if(q.channel)receive&=Ath9kChannelBit(q.channel);
                    else if(!(q.flags&Ath9kScanInclude5GHz))receive&=ATH9K_CHANNEL_MASK_2GHZ;
                    if(!receive)return kIOReturnNotPermitted;
                    cache.clear();scanRequestedMask=scanRemaining=receive;
                    scanCompletedMask=0;
                    scanProbe=Ath9k::ActiveScan::State();
                    scanProbe.requested=(q.flags&Ath9kScanActive)!=0;
                    scanProbe.length=uint8_t(q.ssidLength);
                    memcpy(scanProbe.ssid,q.ssid,q.ssidLength);
                    observeScan=q.channel&&Ath9kChannelIsDFS(q.channel)&&!scanProbe.requested&&
                        owner.getProperty("Ath9kDFSObservation")==kOSBooleanTrue;
                    scan=retune=true;operationDeadline=now()+90000;
                }
                // An accepted manual scan or connection supersedes the timer.
                if(retryDue){cancelTimer();reconnecting=Recovery::None;}
                if(memcmp(country,selected,2))cache.clear();
                memcpy(country,selected,3);refreshMasks();
                error[0]=0;failureRegister=0;
                if(retune){
                    phase=Ath9kPreparing;
                    if(!delay(1))return kIOReturnError;
                }
            }
            ++serial;
            publish();
        }
        bzero(&out,sizeof(out));
        out.version=ATH9K_CONTROL_ABI;out.size=sizeof(out);out.generation=owner._resetGeneration;
        out.capabilities=capabilities();
        out.requestSerial=serial;out.scanSerial=scanSerial;
        out.csaCount=csaCount;out.roamCount=roamCount;
        out.phase=phase;out.channel=background.phase==Visit::None?channel:background.home;
        out.linkUp=authorizedLink;out.iqValid=calibrated;
        out.pmOn=owner._devicePowerOn;out.scanning=scan||background.phase!=Visit::None;
        out.rxChannelMask=uint32_t(rxMask&ATH9K_CHANNEL_MASK_2GHZ);
        out.txChannelMask=uint32_t(txMask&ATH9K_CHANNEL_MASK_2GHZ);
        cache.page(out,unsigned(page));
        for(unsigned i=0;i<out.networkCount;++i){
            auto &b=out.networks[i];
            if((b.flags&Ath9kBSSDFSClient)&&(!dfsEnabled()||!dfs.candidate(b,now())||
               Regulatory::decide5GHz(board.domain,country,{uint8_t(b.channel),0},20,true).result!=Regulatory::Result::Ready))
                b.flags&=~uint32_t(Ath9kBSSDFSClient);
        }
        memcpy(out.country,country,2);
        if(profile.ssidLength){
            out.ssidLength=profile.ssidLength;memcpy(out.ssid,profile.ssid,profile.ssidLength);
            memcpy(out.bssid,profile.bssid,6);out.secure=profile.security==Ath9kWPA2PSK;
            out.powerLimitTwiceDb=profile.powerLimitTwiceDb;
        }
        snprintf(out.phaseName,sizeof(out.phaseName),"%s",phaseName(phase));
        snprintf(out.lastError,sizeof(out.lastError),"%s",error);
        return kIOReturnSuccess;
    }
    IOReturn advancedRequest(const Ath9kAdvancedRequest *,Ath9kAdvancedReply *,void *);
    void channelPlan(Ath9kChannelPlan &plan)const
    {
        plan.rxMask=rxMask;plan.txMask=txMask;
        plan.bandCapabilities=(board.ht?Ath9kBand2GHzHT20:0)|(board.ht40?Ath9kBand2GHzHT40:0)|
            (board.ht5GHz?Ath9kBand5GHzHT20:0)|(board.ht40_5GHz?Ath9kBand5GHzHT40:0);
    }
};

#include "Ath9kFamilyRadio.inl"
#include "Ath9kFamilyRX.inl"
#include "Ath9kFamilyTX.inl"
#include "Ath9kFamilyConnection.inl"
#include "Ath9kFamilyPower.inl"
#include "Ath9kFamilyBackground.inl"
#include "Ath9kFamilyExternal.inl"

bool Ath9kPCIDevice::startFamilyStation()
{
    setProperty("Ath9kFamilyStartStage","family-workloop");
    _iqWorkLoop=IOWorkLoop::workLoop();
    if(!_iqWorkLoop)return false;
    setProperty("Ath9kFamilyStartStage","family-hal-dma-irq");
    _familyStation=new Ath9kFamilyStation(*this);
    if(!_familyStation||!_familyStation->start())return false;
    setProperty("Ath9kFamilyStartStage","family-power");
    if(!initializeDevicePower())return false;
    setProperty("Ath9kFamilyStartStage","family-ethernet");
    if(!createNetworkInterface())return false;
    removeProperty("Ath9kFamilyStartStage");
    setProperty("Ath9kHardwareInitialized",true);
    registerService();
    return true;
}
void Ath9kPCIDevice::stopFamilyStation()
{
    stopDevicePower();
    if(_familyStation&&_iqWorkLoop){
        (void)_iqWorkLoop->runAction([](OSObject *o,void *,void *,void *,void *)->IOReturn{
            auto *d=static_cast<Ath9kPCIDevice *>(o);
            d->_familyStation->shutdown();
            return kIOReturnSuccess;
        },this);
    }
    releaseNetworkInterface();
    delete _familyStation;
    _familyStation=nullptr;
    if(_iqWorkLoop){_iqWorkLoop->release();_iqWorkLoop=nullptr;}
}
IOReturn Ath9kPCIDevice::familyRequest(uint32_t selector,void *input,void *output)
{
    if(!input||!output)return kIOReturnBadArgument;
    return _familyStation->request(selector,*static_cast<const Ath9kControlRequest *>(input),
                                  *static_cast<Ath9kControlReply *>(output));
}
IOReturn Ath9kPCIDevice::familyLinkInfo(Ath9kLinkInfo &info) const
{
    return _familyStation->linkInfo(info);
}
void Ath9kPCIDevice::familyChannelPlan(Ath9kChannelPlan &plan) const
{
    _familyStation->channelPlan(plan);
}
IOReturn Ath9kPCIDevice::familyAdvancedRequest(void *input,void *output,void *client)
{
    return _familyStation->advancedRequest(static_cast<const Ath9kAdvancedRequest *>(input),
        static_cast<Ath9kAdvancedReply *>(output),client);
}
IOReturn Ath9kPCIDevice::familyNetwork(void *data,void *length,void *enable)
{
    return _serviceStopping?kIOReturnNotAttached:_familyStation->network(data,length,enable);
}
void Ath9kPCIDevice::familyPower(bool on){_familyStation->power(on);}
