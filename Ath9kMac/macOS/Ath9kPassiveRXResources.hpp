#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOTimerEventSource.h>
#include "../Hardware/RX/AR9002RXEngine.hpp"
#include "../Hardware/RX/AR9002RXStatus.hpp"
#include "../Hardware/TX/AR9002TX.hpp"
#include "../Hardware/TX/AR9287KeyCache.hpp"
#include "../Hardware/80211/Station.hpp"
#include "../Hardware/80211/LegacyRateControl.hpp"
#include "../Hardware/80211/HTRateControl.hpp"
#include "../Hardware/80211/RXReorder.hpp"
#include "../Hardware/80211/BlockAck.hpp"
#include "../Hardware/80211/PowerSave.hpp"
#include "../Hardware/Regulatory/RegulatoryPolicy.hpp"
#include "../Hardware/80211/RXData.hpp"
#include "../Hardware/Families/AR9002/AR9002ANI.hpp"
#include "../Hardware/Families/AR9002/AR9002NoiseFloor.hpp"
#include "../Hardware/Families/AR9002/AR9287ADCDC.hpp"
class IOMapper;
struct Ath9kSecuritySession;

// Heap-only state. No descriptor arrays or DMA allocations on kernel stack.
struct Ath9kPassiveRXResources {
    Ath9k::AR9287ADCDC::State adcDC;
    uint8_t externalFrame[2048]={};
    Ath9k::AR9287KeyCache::State hardwareKeys;bool keyProgramming=false,keyUpdateInProgress=false,nativeKeyPending=false;
    uint64_t fastChannelSwitches=0,backgroundDMAFallbacks=0;
    uint64_t cryptoEpoch=1,hardwareRXFrames=0,hardwareRXRejected=0;
    static void *operator new(size_t bytes) noexcept {return IOMalloc(bytes);}
    static void operator delete(void *p) noexcept {if(p)IOFree(p,sizeof(Ath9kPassiveRXResources));}
    static constexpr size_t count=1024, stride=128, bufferSize=4092, bufferStride=4096;
    // A finite bank needs headroom for frames already queued in RX DMA while
    // the workloop masks interrupts and quiesces TX/PCU. Never self-link it.
    static constexpr size_t recycleReserve=128, recycleAt=count-recycleReserve;
    static_assert(count<=Ath9k::AR9002LegacyRX::kMaximumDescriptorCount,"RX bank capacity");
    static constexpr uint32_t unclaimedIRQBudget=64;
    static constexpr uint64_t calibrationIntervalMs=30000, iqRetryIntervalMs=5000;
    static constexpr uint64_t iqValidityIntervalMs=1200000;
    static constexpr uint64_t nfRecoveryTimeoutMs=30000,rxNoProgressTimeoutMs=2000;
    static constexpr unsigned rxNormalBudget=32,rxContinuationBudget=128;
    static constexpr unsigned rxSnapshotAttempts=3;
    static constexpr uint64_t rxServiceBudgetMs=2;
    static constexpr size_t descriptorBytes=count*stride;
    static constexpr size_t totalBytes=descriptorBytes+count*bufferStride;
    static constexpr size_t maximumBSS=16;
    IOBufferMemoryDescriptor *memory;
    IODMACommand *command;
    IOMapper *mapper;
    IOInterruptEventSource *interrupt;
    uint8_t *bytes;
    bool memoryPrepared, commandPrepared, attached, mapped, lease, msi, msi64;
    bool attempted, active, iqStarted, eol, retainedForSafety;
    bool irqRegistrationAttempted, pciQuiescedForINI;
    uint16_t pciBeforeIRQ, pciAfterIRQ, pciAfterQuiesce;
    int interruptIndex;
    uint64_t startedMs, publishedMs, lastServiceMs, elapsedMs;
    uint64_t consumed, validFrames, errors, malformed, beacons, irqCalls, irqOwned, polls;
    uint32_t bssCount, bssOverflow;
    bool pollingFallback;
    uint32_t irqUnclaimedStreak, irqObservedISR;
    uint64_t irqSpurious, irqEvents;
    uint64_t irqDescriptors, watchdogDescriptors, iqTimerPolls;
    uint64_t timerContinuationDescriptors,timerWatchdogDescriptors,rxBudgetDeferrals;
    uint64_t crcErrors, phyErrors, decryptErrors, micErrors, frameNotOK;
    uint64_t lengthErrors, corruptDescriptors, otherErrors;
    bool continuous, lastRecycleStopVerified, nfWaiting, iqWaitingForNF;
    bool rxBudgetPending;
    bool streaming;
    static constexpr uint32_t noDescriptor=0xffffffffU;
    uint32_t heldDescriptor=noDescriptor,tailDescriptor=count-1;
    uint64_t descriptorsReplenished,streamKicks,nfLoadsDeferred;
    bool rxDiscardUntilEnd=false;
    uint64_t rxLookaheads,rxLostDONE,rxLateDONE,rxSequenceDrops;
    uint64_t rxSnapshotRetries=0,rxSnapshotRecovered=0,rxSnapshotDeferred=0,rxSnapshotExhausted=0;
    uint32_t rxSnapshotLastIndex=noDescriptor,rxSnapshotLastProbe=0,rxSnapshotLastImage=0,rxSnapshotLastAttempts=0;
    uint64_t rxLastProgressMs,rxEvidenceMs,rxStallSinceMs,rxNoProgressRecoveries;
    uint32_t rxStallSamples;
    uint64_t nfLoadStartConsumed,nfLoadTimeouts,nfTimeoutElapsedMs,nfTimeoutRXProgress;
    Ath9k::AR9002LegacyRX::DMADescriptor streamSnapshot;
    uint8_t streamFrame[4096];
    Ath9k::AR9002NoiseFloor::PeriodicLoad periodicNF;
    uint32_t cursor, nfFailureOffset;
    uint64_t bankRecycles, recycleDescriptors, nfRefreshes, iqAttempts;
    uint64_t earlyBankRecycles, fifoOverruns, fifoRearms;
    uint64_t nextNFMs, nfDeadlineMs, nextIQMs;
    uint64_t rateCounts[256];
    const char *status;
    Ath9k::AR9002RXEngine::State engine;
    Ath9k::Station::State station;
    Ath9k::Regulatory::Decision regulatory;
    Ath9k::Station::Phase publishedPhase=Ath9k::Station::Phase::Disabled;
    bool stationStatePublished=false;
    Ath9k::RXData::Fragments fragments;
    Ath9k::RXReorder::State reorder;Ath9k::BlockAck::State blockAck;
    Ath9k::HTRateControl::State htRateControl;
    bool htRuntimeConfigured=false,txAggregate=false,txBAProgressPending=false;
    uint16_t txBAProgressMask=0;
    // Sum of good DMA lengths (includes FCS and PCU padding, excludes delimiters).
    // Separate from Ethernet delivery and on-air byte counters.
    uint64_t htRXAggregateDMABytes=0;
    uint64_t htRXAggregates=0,htRXSubframes=0,htTXAggregates=0,htTXSubframes=0,htTXPartialBA=0,htTXNoBA=0,htTXRetried=0;
    uint64_t htTXWrongTID=0,htTXNoBATIDIgnored=0,htTXFeedbackDiscarded=0,htTXInvalidFinalSeries=0;
    Ath9k::AR9002TX::Descriptor htLastCompletion;
    bool htLastCompletionValid=false;
    uint8_t htLastCompletionSlot=0,htLastPlanUsed=0;
    uint32_t htLastCompletionGeneration=0;
    uint16_t programmedBEcwMin=0,programmedBEcwMax=0,programmedRXFilter=0;uint8_t programmedBEaifs=0;
    uint16_t txQueues=1;uint8_t activeTXQueue=0;
    bool wmmConfigured=false,edcaValid[4]={};
    Ath9k::WMM::Parameters programmedAC[4];Ath9k::WMM::Scheduler scheduler;
    uint64_t txACSubmitted[4]={},txACCompleted[4]={};
    uint8_t schedulerScratch[2048]={};
    uint8_t baScratch[64]={};
    Ath9k::AR9002ANI::State ani;
    int16_t beaconRSSI;
    Ath9kSecuritySession *security;
    bool stationRequested,stationConfigured,stationLink,txInFlight,txBlocked,txStopVerified;
    bool rfKillBlocked;
    uint16_t programmedAID;
    uint8_t programmedSlot,programmedCWMin;
    bool txMemoryPrepared,txCommandPrepared,txMapped;
    uint8_t txPower;
    Ath9k::AR9002TX::FIFOState txFIFO;
    uint64_t txStatusCompletions=0,txStatusRetryEstimate=0,txStatusFinalSeries[4]={},txDataFinalMCS[16]={};
    uint8_t lastDataFinalRate=0;bool dataFinalRateValid=false;
    IOBufferMemoryDescriptor *txMemory;
    IODMACommand *txCommand;
    uint8_t *txBytes;
    uint32_t txDescriptorDMA,txBufferDMA;
    static constexpr unsigned txHardwareSlots=Ath9k::AR9002TX::kMaximumBatch,txSlotStride=4096;
    uint32_t txDescriptorDMAs[txHardwareSlots],txBufferDMAs[txHardwareSlots];
    uint8_t saeTXFrame[1024]={}; // One management frame per batch.
    uint32_t txBatchLimit=txHardwareSlots,txBatchCount,txBatchDone,txBatchHighWater;
    uint64_t txBatches,txBatchFrames,txImmediateKicks;
    IOTimerEventSource *txTimer=nullptr;
    bool txTimerAttached=false,txTimerArmed=false;
    uint32_t txCompletionPollMs=1;
    uint64_t txTimerCalls=0,txTimerArms=0,txTimerFailures=0,txTimerNoProgress=0,txTimerIgnored=0;
    uint64_t txTimerTotalUs=0,txTimerMaxUs=0,txTimerDueMs=0,txTimerLastServiceMs=0,txTimerMaxLatenessMs=0;
    uint64_t txMPDUCompletionsBySource[4]={},txStatusCompletionsBySource[4]={};
    uint64_t txBatchLaunchedUs=0,txObservedBatches=0,txBatchObservedTotalUs=0,txBatchObservedMaxUs=0;
    uint64_t txLiveExtensions=0,txLiveExtendedFrames=0;
    bool txLiveChaining=false;
    struct RateTraffic {uint64_t attempts=0,successes=0,bytes=0,failedPackets=0,transportErrors=0;};
    RateTraffic txRateTraffic[3][12]; // data, EAPOL, management; lifetime totals
    RateTraffic txHTTraffic[16];
    RateTraffic txSizeTraffic[3][3]; // <=256, <=1024, >1024 MAC bytes
    uint64_t calibrationRXBase=0;
    uint64_t serviceCalls=0,serviceTotalUs=0,serviceMaxUs=0,txServiceMaxUs=0,rxDrainMaxUs=0;
    uint64_t ccmpEncryptCalls=0,ccmpEncryptTotalUs=0,ccmpDecryptCalls=0,ccmpDecryptTotalUs=0;
    uint32_t txQueueHighWater=0;
    uint64_t txBatchLaunchedMs,txLastBatchElapsedMs,txMaxBatchElapsedMs;
    bool txServicing=false;
    uint16_t txRTSThreshold=2347;
    struct TXSlot {
        Ath9k::AR9002TX::Descriptor image;
        Ath9k::LegacyRateControl::Plan rates;
        uint8_t primaryRate=0,softwareRetries=0,tid=0;uint16_t length=0,sequence=0;
        bool management=false,eapol=false,authorizes=false,keepalive=false,hardwareCCMP=false,apProbe=false;uint64_t externalM4=0;
        uint8_t saeTransaction=0;
        uint32_t saeAssociation=0;
        uint64_t saeCookie=0;
        bool disconnect=false;
        Ath9k::PowerSave::Null powerNull=Ath9k::PowerSave::Null::None;
    } txSlots[txHardwareSlots];
    Ath9k::AR9002TX::Descriptor txSnapshot;
    Ath9k::AR9002TX::Descriptor txFailureSnapshot;
    uint64_t txStartedMs,txSubmitted,txCompleted,txACKed,txFailed,txTimeouts,ethernetRX,ethernetTX;
    bool useLegacyRateControl=true;
    Ath9k::LegacyRateControl::State rateControl;
    Ath9k::LegacyRateControl::Plan inFlightRates;
    uint8_t lastPrimaryRate,lastFinalRate;
    uint64_t txRetryEstimate,txFinalSeries[4],ethernetRXBytes,ethernetTXBytes;
    uint64_t throughputAtMs,throughputRXBytes,throughputTXBytes,rxBitsPerSecond,txBitsPerSecond;
    uint32_t linkRXRateKbps=0,linkTXRateKbps=0;
    uint64_t txAbortAttempts,txAbortSucceeded,txStopFailures;
    Ath9k::AR9002TX::StopReport txStopReport;
    Ath9k::AR9002TX::StopReport latestTXStopReport;
    uint64_t foreignDataDrops,linkUps,wpa2Authorizations;
    uint64_t nextKeepaliveMs=0,keepaliveSent=0,keepaliveACKed=0;
    Ath9k::PowerSave::State powerSave;
    bool scanTX=false;
    bool radioDozing=false,stationPowerBit=false,stationPowerTimers=false;
    uint32_t stationPowerScheduleGeneration=0;
    Ath9k::RegisterPlan stationPowerPlan;
    uint32_t stationPowerFailedOffset=0;
    uint16_t lastAssociatedAID;
    uint64_t liveNFRefreshes,dmaResetAttempts,dmaResetQuiescences,dmaResetRestarts,dmaResetWindowMs;
    uint64_t controlDMAResetAttempts=0,controlDMAResetProofs=0,controlDMAResetFailures=0;
    uint64_t powerDMAResetAttempts=0,powerDMAResetProofs=0,powerDMAResetFailures=0;
    uint32_t dmaResetBurst,dmaResetLastCommand,dmaResetLastDMA,dmaResetProofCommand,dmaResetProofDMA;
    uint32_t dmaResetLastTXEnabled,dmaResetLastTXPending,dmaResetProofTXEnabled,dmaResetProofTXPending;
    bool txPendingReset;
    bool cleanResetRequested=false;
    bool stalledPCUResetAuthorized=false;
    uint64_t runtimeRecoveryRequests;
    const char *runtimeRecoveryReason="none";
    const char *dmaResetReason="none";
    bool dmaResetRestartPending,dmaResetProofVerified,temperatureDue;
    uint32_t txHead,txCount;
    static constexpr unsigned txCapacity=34,txMemoryBytes=txHardwareSlots*txSlotStride;
    uint32_t txOutstanding()const {
        if(!txInFlight)return txCount;
        if(!txBatchCount||txBatchCount>txHardwareSlots||txBatchDone>txBatchCount)return txCapacity;
        return txCount+txBatchCount-txBatchDone;
    }
    bool txEAPOL[txCapacity],txAuthorizes[txCapacity],inFlightEAPOL,inFlightAuthorizes,inFlightManagement;
    uint8_t txFrames[txCapacity][2048];
    uint16_t txLengths[txCapacity];
    bool txManagement[txCapacity];uint8_t txSoftwareRetries[txCapacity];
    bool txKeepalive[txCapacity]={},txPlaintext[txCapacity]={},txHardware[txCapacity]={};uint64_t txExternalM4[txCapacity]={};
    uint8_t amsduScratch[2048]={};uint64_t txAMSDUs=0,txAMSDUMSDUs=0;
    Ath9k::PowerSave::Null txPowerNull[txCapacity]={};
    uint8_t managementScratch[2048],ethernetScratch[1514];
    uint8_t rxScratch[4096];
    uint32_t descriptorDMA[count], bufferDMA[count];
    Ath9k::AR9002LegacyRX::DMADescriptor images[count];
    struct BSS {
        Ath9k::BeaconParser::Beacon beacon;
        int8_t rssi;
        bool rssiValid;
        uint32_t seen;
        uint16_t frequencyMHz;
        uint32_t generation;
        uint64_t lastSeenMs;
    } bss[maximumBSS];
    Ath9k::AR9002LegacyRX::DMADescriptor *descriptor(size_t i) {
        return reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(bytes+i*stride);
    }
    uint8_t *buffer(size_t i) {return bytes+descriptorBytes+i*bufferStride;}
    bool queuedAMSDU(unsigned i)const{return txLengths[i]>=26&&(txFrames[i][0]&0xfcU)==0x88U&&(txFrames[i][24]&0x80U);}
    bool canAggregateTX(unsigned i)const{
        const auto *frame=txFrames[i];
        return !txManagement[i]&&!txEAPOL[i]&&txLengths[i]>=26&&
            (frame[0]&0xfcU)==0x88U&&!(frame[4]&1U)&&!(frame[24]&0x80U);
    }
    uint8_t queuedTID(unsigned i)const{return txLengths[i]>=26&&(txFrames[i][0]&0x8cU)==0x88U?txFrames[i][24]&15U:0;}
    uint8_t queuedAC(unsigned i)const{
        return txQueues==1||!station.qosActive()?0:txManagement[i]||txEAPOL[i]?3:Ath9k::WMM::category(queuedTID(i));
    }
    bool scheduleTX(){
        unsigned first[4]={txCapacity,txCapacity,txCapacity,txCapacity},chosen=txCapacity;uint8_t available=0;
        for(unsigned j=0;j<txCount;++j){const auto i=(txHead+j)%txCapacity;
            if(txManagement[i]||txEAPOL[i]){chosen=j;break;}
            if(powerSave.blocksData())continue;
            if(station.htActive&&blockAck.transmit(queuedTID(i)).pending)continue;
            const auto ac=queuedAC(i);if(first[ac]==txCapacity){first[ac]=j;available|=uint8_t(1U<<ac);}
        }
        if(chosen==txCapacity){const auto ac=scheduler.choose(available);if(ac>=4)return false;chosen=first[ac];}
        if(chosen){
            const auto i=(txHead+chosen)%txCapacity;memcpy(schedulerScratch,txFrames[i],txLengths[i]);
            const auto n=txLengths[i];const auto retries=txSoftwareRetries[i];
            const bool management=txManagement[i],eapol=txEAPOL[i],authorizes=txAuthorizes[i],keepalive=txKeepalive[i],plain=txPlaintext[i],hardware=txHardware[i];const uint64_t externalM4=txExternalM4[i];
            const auto powerNull=txPowerNull[i];
            for(unsigned j=chosen;j;--j){const auto to=(txHead+j)%txCapacity,from=(txHead+j-1)%txCapacity;
                memcpy(txFrames[to],txFrames[from],txLengths[from]);txLengths[to]=txLengths[from];
                txManagement[to]=txManagement[from];txEAPOL[to]=txEAPOL[from];txAuthorizes[to]=txAuthorizes[from];
                txKeepalive[to]=txKeepalive[from];txPlaintext[to]=txPlaintext[from];txHardware[to]=txHardware[from];txExternalM4[to]=txExternalM4[from];txSoftwareRetries[to]=txSoftwareRetries[from];}
            for(unsigned j=chosen;j;--j)txPowerNull[(txHead+j)%txCapacity]=txPowerNull[(txHead+j-1)%txCapacity];
            memcpy(txFrames[txHead],schedulerScratch,n);txLengths[txHead]=n;txSoftwareRetries[txHead]=retries;
            txManagement[txHead]=management;txEAPOL[txHead]=eapol;txAuthorizes[txHead]=authorizes;txKeepalive[txHead]=keepalive;txPlaintext[txHead]=plain;txHardware[txHead]=hardware;txExternalM4[txHead]=externalM4;
            txPowerNull[txHead]=powerNull;
        }
        activeTXQueue=queuedAC(txHead);return true;
    }
};
