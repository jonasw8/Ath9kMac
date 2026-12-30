#include "Ath9kRuntime.hpp"

void Ath9kPCIDevice::publishStationPeerLoss(uint64_t now)
{
    const auto *r=_passiveRX;
    const auto &s=r->station;
    auto *evidence=OSDictionary::withCapacity(25);
    if(!evidence)return;
    const auto number=[&](const char *key,uint64_t value){
        if(auto *n=OSNumber::withNumber(value,64)){
            evidence->setObject(key,n);
            n->release();
        }
    };
    const auto age=[&](const char *key,uint64_t last){
        if(last&&last<=now)number(key,now-last);
    };
    number("UptimeMs",now);
    number("ResetGeneration",_resetGeneration);
    number("Channel",s.config.channel);
    number("PeerTimeoutMs",s.beaconTimeoutMs());
    age("BeaconAgeMs",s.lastBeaconFrame);
    age("ProtectedRXAgeMs",s.lastProtectedRX);
    age("ProbeResponseAgeMs",s.lastProbeResponse);
    age("RXProgressAgeMs",r->rxLastProgressMs);
    number("ProbesThisSilence",s.probeAttempts);
    number("ProbesSubmitted",s.probeRequests);
    number("ProbesACKed",s.probeACKed);
    number("ProbesWithoutACK",s.probeWithoutACK);
    number("ProbeResponses",s.probeResponses);
    number("RXDescriptorsConsumed",r->consumed);
    number("RXValidFrames",r->validFrames);
    number("RXCursor",r->cursor);
    number("RXLastISR",r->engine.lastISR);
    number("RXIRQCalls",r->irqCalls);
    number("TXQueued",r->txCount);
    number("TXCompleted",r->txCompleted);
    evidence->setObject("ProbePending",s.pendingProbe?kOSBooleanTrue:kOSBooleanFalse);
    evidence->setObject("RXRunning",r->engine.running?kOSBooleanTrue:kOSBooleanFalse);
    evidence->setObject("RXBudgetPending",r->rxBudgetPending?kOSBooleanTrue:kOSBooleanFalse);
    evidence->setObject("IQValid",_iqIntegratedReport.iqValid?kOSBooleanTrue:kOSBooleanFalse);
    evidence->setObject("IQPending",_iqIntegratedReport.asyncIQ.pending?kOSBooleanTrue:kOSBooleanFalse);
    // One snapshot, taken before the station phase, keys and queues change.
    setProperty("Ath9kLastPeerActivityTimeout",evidence);
    evidence->release();
}

void Ath9kPCIDevice::publishPassiveRX()
{
    const auto *r=_passiveRX;if (!r) return;
    if(_networkSink.publish)_networkSink.publish(_networkSink.context);
    setProperty("Ath9kPassiveRXStatus",r->status?r->status:"not-started");
    setProperty("Ath9kHTProgrammedWidthMHz",static_cast<UInt64>(_iqIntegratedReport.asyncIQ.ht40?40:20),8);
    setProperty("Ath9kHTNegotiatedWidthMHz",static_cast<UInt64>(r->station.ht40Active?40:20),8);
    setProperty("Ath9kHardwareCCMPTXRequested",r->station.config.hardwareCCMP);
    setProperty("Ath9kHardwareCCMPTXProgrammed",r->hardwareKeys.programmed&&r->hardwareKeys.generation==_resetGeneration);
    setProperty("Ath9kHardwareCCMPFrames",r->hardwareKeys.frames,64);
    setProperty("Ath9kHardwareCCMPInstalls",r->hardwareKeys.installs,64);
    setProperty("Ath9kHardwareCCMPFailures",r->hardwareKeys.failures,64);
    setProperty("Ath9kHardwareCCMPRXEnabled",r->engine.hardwareDecrypt);
    setProperty("Ath9kHardwareCCMPRXFrames",r->hardwareRXFrames,64);
    setProperty("Ath9kHardwareCCMPRXRejected",r->hardwareRXRejected,64);
    setProperty("Ath9kCCMPKeyEpoch",r->cryptoEpoch,64);
    setProperty("Ath9kADCDCValid",r->adcDC.valid);setProperty("Ath9kADCDCPending",r->adcDC.pending);
    setProperty("Ath9kADCDCCompletions",r->adcDC.completed,64);
    setProperty("Ath9kADCDCTimeouts",r->adcDC.timeouts,64);
    setProperty("Ath9kPMFNegotiated",r->security&&r->security->pmf.negotiated);
    if(r->security){setProperty("Ath9kPMFGroupAccepted",r->security->pmf.accepted,64);
        setProperty("Ath9kPMFMICErrors",r->security->pmf.micErrors,64);setProperty("Ath9kPMFReplayErrors",r->security->pmf.replays,64);
        setProperty("Ath9kPMFUnprotectedDrops",r->security->pmf.unprotected,64);}
    setProperty("Ath9kExternalSMEActive",_advanced&&_advanced->active);
    setProperty("Ath9kExternalRoamLinkHold",_advanced&&_advanced->roamHold);
    if(_advanced){setProperty("Ath9kExternalEventOverflows",_advanced->overflows,64);
        setProperty("Ath9kExternalBSSDrops",_advanced->droppedBSS,64);
        setProperty("Ath9kExternalScanDoneEvents",_advanced->scanDoneEvents,64);
        setProperty("Ath9kExternalScanSerial",_advanced->scanSerial,64);
        setProperty("Ath9kExternalAuthRequests",_advanced->authRequests,64);
        setProperty("Ath9kExternalAuthFramesQueued",_advanced->authFramesQueued,64);
        setProperty("Ath9kExternalSAESupersededFrames",_advanced->saeSuperseded,64);
        setProperty("Ath9kExternalSAECommitSubmitted",_advanced->saeTX[0].submitted,64);
        setProperty("Ath9kExternalSAECommitACKed",_advanced->saeTX[0].acked,64);
        setProperty("Ath9kExternalSAECommitNoACK",_advanced->saeTX[0].noACK,64);
        setProperty("Ath9kExternalSAEConfirmSubmitted",_advanced->saeTX[1].submitted,64);
        setProperty("Ath9kExternalSAEConfirmACKed",_advanced->saeTX[1].acked,64);
        setProperty("Ath9kExternalSAEConfirmNoACK",_advanced->saeTX[1].noACK,64);
        setProperty("Ath9kExternalAuthResponses",_advanced->authResponses,64);
        setProperty("Ath9kExternalAssociationResponses",_advanced->associationResponses,64);
        setProperty("Ath9kExternalLastAuthStatus",static_cast<UInt64>(_advanced->lastAuthStatus),16);
        setProperty("Ath9kExternalLastAssociationStatus",static_cast<UInt64>(_advanced->lastAssociationStatus),16);
        setProperty("Ath9kExternalAuthPreparationPending",_advanced->readyPending);}
    setProperty("Ath9kLegacyRXDMAHardwareMapped",r->mapped);
    setProperty("Ath9kPassiveRXIRQAttached",r->attached);
    setProperty("Ath9kPassiveRXIRQMode",r->msi?"msi":"legacy-level");
    setProperty("Ath9kPassiveRXIRQServiceMode",r->pollingFallback?"polling-fallback":"interrupts-and-watchdog");
    setProperty("Ath9kPassiveRXIRQPollingFallback",r->pollingFallback);
    setProperty("Ath9kPassiveRXIRQRegisterProfile","ar9287-legacy-mac-hif");
    setProperty("Ath9kPassiveRXPCIQuiescedForINI",r->pciQuiescedForINI);
    setProperty("Ath9kPassiveRXActive",r->active);
    setProperty("Ath9kPassiveRXContinuous",r->continuous);
    setProperty("Ath9kPassiveRXLastRecycleStopVerified",r->lastRecycleStopVerified);
    setProperty("Ath9kPassiveRXNFWaiting",r->nfWaiting);
    setProperty("Ath9kPassiveRXIQWaitingForNF",r->iqWaitingForNF);
    setProperty("Ath9kPassiveRXFailureValid",r->engine.failure);
    setProperty("Ath9kPassiveRXRecycleMode",r->streaming?"held-descriptor-replenish":r->continuous?"verified-stop-rearm":"finite-bank");
    setProperty("Ath9kPassiveRXStreaming",r->streaming);
    setProperty("Ath9kPassiveRXHardwareReady",r->active);
    setProperty("Ath9kPassiveRXDMABlocked",!r->active);
    setProperty("Ath9kPassiveRXBlocker",r->active?"ready":(r->attempted?"capture-ended":r->status));
    const char *blocker=!r->active?r->status:!r->stationRequested?"station-profile-not-selected":
        r->rfKillBlocked?"hardware-rfkill-blocked":!_iqIntegratedReport.iqValid?"awaiting-valid-iq":!r->stationConfigured?"station-tx-not-configured":
        !_networkEnabled?"interface-disabled":!r->stationLink?W::name(r->station.phase):"none";
    setProperty("Ath9kPassiveRXNextStageBlocker",blocker);
    setProperty("Ath9kDriverRuntimeProfile","ar9287-station-2g-ht20-ht40-legacy-regulated-channel-1-13");
    setProperty("Ath9kDriverHTAssociation",r->station.htActive);
    setProperty("Ath9kDriverWMM",r->station.qosActive());
    setProperty("Ath9kScanActiveTX",r->scanTX);
    if(_control){setProperty("Ath9kScanProbes",_control->activeScan.sent,64);
        setProperty("Ath9kScanProbeDeferrals",_control->activeScan.deferred,64);}
    setProperty("Ath9kWMMFourACConfigured",r->wmmConfigured&&r->station.qosActive());
    setProperty("Ath9kWMMOwnedQueueMask",static_cast<UInt64>(r->txQueues),16);
    uint16_t txBAMask=0,rxBAMask=0;
    for(unsigned tid=0;tid<16;++tid){
        if(r->blockAck.transmit(tid).active)txBAMask|=uint16_t(1U<<tid);
        if(r->reorder.tids[tid].active)rxBAMask|=uint16_t(1U<<tid);}
    setProperty("Ath9kTXBAActiveTIDs",static_cast<UInt64>(txBAMask),16);
    setProperty("Ath9kRXBAActiveTIDs",static_cast<UInt64>(rxBAMask),16);
    setProperty("Ath9kBAMaximumWindow",static_cast<UInt64>(Ath9k::HT20::kWindow),16);
    setProperty("Ath9kStationPowerSaveEnabled",r->powerSave.enabled);
    setProperty("Ath9kStationRadioDozing",r->radioDozing);
    setProperty("Ath9kStationPowerSavePhase",static_cast<UInt64>(r->powerSave.phase),8);
    setProperty("Ath9kStationPowerSaveEntries",r->powerSave.entries,64);
    setProperty("Ath9kStationPowerSaveExits",r->powerSave.exits,64);
    setProperty("Ath9kStationPowerSaveFailures",r->powerSave.failures,64);
    setProperty("Ath9kStationPowerSaveDozes",r->powerSave.dozes,64);
    setProperty("Ath9kStationPowerSaveWakes",r->powerSave.wakes,64);
    setProperty("Ath9kStationPowerSaveFailedOffset",static_cast<UInt64>(r->stationPowerFailedOffset),32);
    setProperty("Ath9kStationUAPSDTriggers",r->powerSave.triggers,64);
    setProperty("Ath9kStationUAPSDEOSP",r->powerSave.eosp,64);
    setProperty("Ath9kStationUAPSDTimeouts",r->powerSave.triggerTimeouts,64);
    setProperty("Ath9kStationTIMValid",r->powerSave.beacon.valid);
    setProperty("Ath9kStationTIMUnicastPending",r->powerSave.beacon.unicast);
    setProperty("Ath9kStationTIMMulticastPending",r->powerSave.beacon.multicast);
    setProperty("Ath9kStationDTIMPeriod",static_cast<UInt64>(r->powerSave.beacon.dtimPeriod),8);
    for(unsigned q=0;q<4;++q){char key[64];
        snprintf(key,sizeof(key),"Ath9kWMMAC%uSubmitted",q);setProperty(key,r->txACSubmitted[q],64);
        snprintf(key,sizeof(key),"Ath9kWMMAC%uCompleted",q);setProperty(key,r->txACCompleted[q],64);}
    setProperty("Ath9kDriverAMPDU",r->blockAck.tx.active);
    setProperty("Ath9kTXAMSDUEnabled",r->station.config.amsduEnabled);
    setProperty("Ath9kTXAMSDUFrames",r->txAMSDUs,64);setProperty("Ath9kTXAMSDUMSDUs",r->txAMSDUMSDUs,64);
    setProperty("Ath9kPeerSMPS",static_cast<UInt64>(r->station.htPeer.smps),8);
    setProperty("Ath9kBAExpiredTX",r->blockAck.expiredTX,64);setProperty("Ath9kBAExpiredRX",r->blockAck.expiredRX,64);
    setProperty("Ath9kDriverPowerPolicy","serialized-global-sleep-wake-verified-reset");
    setProperty("Ath9kDriverPCIePMComplete",false);
    setProperty("Ath9kDriverCredentialSource",_control&&_control->owned&&!_control->legacy?
        "userspace-pmk-volatile":"legacy-plist-opt-in");
    setProperty("Ath9kDriverOperationalState",_recoveryUncertain?"recovery-uncertain":
        r->rfKillBlocked?"rfkill-receive-only":r->stationLink?"associated":stationTXOperational()?"station-ready":r->active?"receive-only":"stopped");
    setProperty("Ath9kPHYOperational",r->active);
    setProperty("Ath9kRXOperational",r->active);
    setProperty("Ath9kIntegratedINIDMAReady",r->active);
    setProperty("Ath9kPassiveRXTXInhibited",!stationTXOperational());
    setProperty("Ath9kStationConfigured",r->stationConfigured);
    setProperty("Ath9kStationTXInFlight",r->txInFlight);
    setProperty("Ath9kStationTXStopVerified",r->txStopVerified);
    setProperty("Ath9kAllDMAStopVerified",r->engine.stopped&&(!r->txMapped||r->txStopVerified));
    setProperty("Ath9kStationState",W::name(r->station.phase));
    setProperty("Ath9kStationLink",r->stationLink);
    const auto readiness=Ath9k::Ath9kHAL::passiveRXReadiness(_iqIntegratedReport.preparationPassed,
        r->active&&_iqIntegratedReport.phyActiveConfirmed,r->mapped,r->attached,
        r->active&&!r->retainedForSafety&&!_recoveryUncertain&&!_passivePowerBlocked);
    setProperty("Ath9kPassiveRXReady",readiness.ready());
    setProperty("Ath9kPHYInitialized",readiness.radioChannelCalibrated&&readiness.phyActivated);
    setProperty("Ath9kHardwareInitialized",readiness.ready());
    setProperty("Ath9kIntegratedINITXEnabled",stationTXOperational());
    const auto groupCipher=r->security?r->security->supplicant.keys.groupCipher:AthSecurity::GroupCipher::Unsupported;
    setProperty("Ath9kStationGroupCipher",groupCipher==AthSecurity::GroupCipher::TKIP?"tkip":
        groupCipher==AthSecurity::GroupCipher::CCMP?"ccmp":"none");
    setProperty("Ath9kStationTKIPGroupRX",_tkipGroupRX,64);
    setProperty("Ath9kStationTKIPMICFailures",_tkipMICFailures,64);
    setProperty("Ath9kStationTKIPReportsQueued",_tkipReportsQueued,64);
    setProperty("Ath9kStationTKIPBlockedUntilMs",_tkipBlockedUntil,64);
    setProperty("Ath9kStationWPA2Authorized",r->security&&r->security->authorized);
    if(r->active&&r->security&&r->security->external)
        setProperty("Ath9kStationSecurityStatus",r->security->authorized?"authorized":
            r->station.phase==W::Phase::Associated?"handshake-in-progress":"waiting-association");
    setProperty("Ath9kIntegratedINIRFKillBlocked",r->rfKillBlocked);
    setProperty("Ath9kHardwarePhase",_recoveryUncertain?"recovery-uncertain":
        r->active?(r->stationLink?"associated":"receiving"):"stopped");
    setProperty("Ath9kPassiveRXDMAStopVerified",r->engine.stopped);
    setProperty("Ath9kPassiveRXBusMasterAttempted",r->engine.busMasterAttempted);
    setProperty("Ath9kPassiveRXDMAStartAttempted",r->engine.rxAttempted);
    setProperty("Ath9kPassiveRXStopIRQVerified",r->engine.interruptsOff);
    setProperty("Ath9kPassiveRXStopDMAIdle",r->engine.dmaIdle);
    setProperty("Ath9kPassiveRXStopPCUIdle",r->engine.pcuIdle);
    setProperty("Ath9kPassiveRXStopBusMasterOff",r->engine.busMasterOff);
    setProperty("Ath9kPassiveRXEngineStage",r->engine.stage);
    setProperty("Ath9kPassiveRXFailureStage",r->engine.failedStage);
    setProperty("Ath9kPassiveRXFailureOperation",r->engine.failedOperation);
    setProperty("Ath9kPassiveRXFailureObservedValid",r->engine.failedObservedValid);
    setProperty("Ath9kPassiveRXFailureExpectedValid",r->engine.failedExpectedValid);
    setProperty("Ath9kPassiveRXFailureDuringStop",r->engine.failedDuringStop);
    setProperty("Ath9kPassiveRXStopCommandValid",r->engine.stopCommandValid);
    setProperty("Ath9kPassiveRXStopObservationValid",r->engine.stopObservationValid);
    setProperty("Ath9kPassiveRXStopDMAStatusValid",r->engine.stopDMAStatusValid);
    setProperty("Ath9kPassiveRXBuffersRetainedForSafety",r->retainedForSafety);
    setProperty("Ath9kPassiveRXIQStarted",r->iqStarted);
    setProperty("Ath9kPassiveRXIRQObserved",r->irqOwned!=0);
    setProperty("Ath9kPassiveRXBeaconObserved",r->beacons!=0);
    setProperty("Ath9kPassiveRXEOLObserved",r->eol);
    setProperty("Ath9kLegacyRXHardwarePathStatus",r->active?"legacy-rx-capture-active":r->status);
#define RXNUMBER(key,value) setProperty(key,static_cast<UInt64>(value),sizeof(value)>4?64:32)
    RXNUMBER("Ath9kPassiveRXPCICommandBeforeIRQ",r->pciBeforeIRQ);
    RXNUMBER("Ath9kPassiveRXPCICommandAfterIRQ",r->pciAfterIRQ);
    RXNUMBER("Ath9kPassiveRXPCICommandAfterQuiesce",r->pciAfterQuiesce);
    RXNUMBER("Ath9kPassiveRXDescriptors",R::count);
    RXNUMBER("Ath9kPassiveRXDescriptorsConsumed",r->consumed);
    RXNUMBER("Ath9kPassiveRXBankCursor",r->cursor);
    RXNUMBER("Ath9kPassiveRXBankRecycles",r->bankRecycles);
    RXNUMBER("Ath9kPassiveRXDescriptorsReplenished",r->descriptorsReplenished);
    RXNUMBER("Ath9kPassiveRXStreamKicks",r->streamKicks);
    RXNUMBER("Ath9kPassiveRXLookaheads",r->rxLookaheads);
    RXNUMBER("Ath9kPassiveRXLostDONE",r->rxLostDONE);
    RXNUMBER("Ath9kPassiveRXLateDONE",r->rxLateDONE);
    RXNUMBER("Ath9kPassiveRXSnapshotAttemptLimit",R::rxSnapshotAttempts);
    RXNUMBER("Ath9kPassiveRXSnapshotRetries",r->rxSnapshotRetries);
    RXNUMBER("Ath9kPassiveRXSnapshotRecovered",r->rxSnapshotRecovered);
    RXNUMBER("Ath9kPassiveRXSnapshotDeferred",r->rxSnapshotDeferred);
    RXNUMBER("Ath9kPassiveRXSnapshotExhausted",r->rxSnapshotExhausted);
    RXNUMBER("Ath9kPassiveRXSnapshotLastIndex",r->rxSnapshotLastIndex);
    RXNUMBER("Ath9kPassiveRXSnapshotLastProbe",r->rxSnapshotLastProbe);
    RXNUMBER("Ath9kPassiveRXSnapshotLastImage",r->rxSnapshotLastImage);
    RXNUMBER("Ath9kPassiveRXSnapshotLastAttempts",r->rxSnapshotLastAttempts);
    RXNUMBER("Ath9kPassiveRXSequenceDrops",r->rxSequenceDrops);
    RXNUMBER("Ath9kPassiveRXLastProgressMs",r->rxLastProgressMs);
    RXNUMBER("Ath9kPassiveRXStallSamples",r->rxStallSamples);
    RXNUMBER("Ath9kPassiveRXNoProgressRecoveries",r->rxNoProgressRecoveries);
    RXNUMBER("Ath9kPassiveRXHeldDescriptor",r->heldDescriptor);
    RXNUMBER("Ath9kPassiveRXTailDescriptor",r->tailDescriptor);
    setProperty("Ath9kStationNFLoadPending",r->periodicNF.pending);
    setProperty("Ath9kStationNFLoadDeferred",r->periodicNF.deferred&&r->periodicNF.pending);
    RXNUMBER("Ath9kStationNFLoadDeferredCount",r->nfLoadsDeferred);
    RXNUMBER("Ath9kStationNFLoadElapsedMs",r->periodicNF.elapsedMs);
    RXNUMBER("Ath9kStationNFLoadLastAGC",r->periodicNF.lastAGC);
    RXNUMBER("Ath9kStationNFLoadPolls",r->periodicNF.report.polls);
    RXNUMBER("Ath9kStationNFLoadTimeouts",r->nfLoadTimeouts);
    RXNUMBER("Ath9kStationNFRecoveryTimeoutMs",R::nfRecoveryTimeoutMs);
    RXNUMBER("Ath9kStationNFTimeoutElapsedMs",r->nfTimeoutElapsedMs);
    RXNUMBER("Ath9kStationNFTimeoutRXProgress",r->nfTimeoutRXProgress);
    RXNUMBER("Ath9kRXDMARuntimeRecoveryRequests",r->runtimeRecoveryRequests);
    setProperty("Ath9kRXDMARuntimeRecoveryReason",r->runtimeRecoveryReason);
    RXNUMBER("Ath9kPassiveRXRecycleThreshold",R::recycleAt);
    RXNUMBER("Ath9kPassiveRXEarlyBankRecycles",r->earlyBankRecycles);
    RXNUMBER("Ath9kPassiveRXFIFOOverruns",r->fifoOverruns);
    RXNUMBER("Ath9kPassiveRXFIFORearms",r->fifoRearms);
    RXNUMBER("Ath9kPassiveRXRecycleDescriptorsConsumed",r->recycleDescriptors);
    RXNUMBER("Ath9kPassiveRXElapsedMs",r->elapsedMs);
    RXNUMBER("Ath9kDiagnosticResetGeneration",_resetGeneration);
    RXNUMBER("Ath9kDiagnosticRXStartedMs",r->startedMs);
    RXNUMBER("Ath9kDiagnosticPublishedAtMs",r->lastServiceMs);
    RXNUMBER("Ath9kPassiveRXNFRefreshes",r->nfRefreshes);
    RXNUMBER("Ath9kStationLiveNFRefreshes",r->liveNFRefreshes);
    setProperty("Ath9kStationTemperatureDeferred",r->temperatureDue);
    RXNUMBER("Ath9kControlDMAResetAttempts",r->controlDMAResetAttempts);
    RXNUMBER("Ath9kControlDMAResetProofs",r->controlDMAResetProofs);
    RXNUMBER("Ath9kControlDMAResetFailures",r->controlDMAResetFailures);
    RXNUMBER("Ath9kPowerDMAResetAttempts",r->powerDMAResetAttempts);
    RXNUMBER("Ath9kPowerDMAResetProofs",r->powerDMAResetProofs);
    RXNUMBER("Ath9kPowerDMAResetFailures",r->powerDMAResetFailures);
    RXNUMBER("Ath9kRXDMAResetAttempts",r->dmaResetAttempts);
    RXNUMBER("Ath9kRXDMAResetQuiescences",r->dmaResetQuiescences);
    RXNUMBER("Ath9kRXDMAResetRestarts",r->dmaResetRestarts);
    RXNUMBER("Ath9kRXDMAResetLastCommand",r->dmaResetLastCommand);
    RXNUMBER("Ath9kRXDMAResetLastDMA",r->dmaResetLastDMA);
    RXNUMBER("Ath9kRXDMAResetProofCommand",r->dmaResetProofCommand);
    RXNUMBER("Ath9kRXDMAResetProofDMA",r->dmaResetProofDMA);
    RXNUMBER("Ath9kRXDMAResetLastTXEnabled",r->dmaResetLastTXEnabled);
    RXNUMBER("Ath9kRXDMAResetLastTXPending",r->dmaResetLastTXPending);
    RXNUMBER("Ath9kRXDMAResetProofTXEnabled",r->dmaResetProofTXEnabled);
    RXNUMBER("Ath9kRXDMAResetProofTXPending",r->dmaResetProofTXPending);
    setProperty("Ath9kRXDMAResetReason",r->dmaResetReason);
    setProperty("Ath9kRXDMAResetRequired",r->engine.resetRequired);
    setProperty("Ath9kRXDMAResetProofVerified",r->dmaResetProofVerified);
    RXNUMBER("Ath9kPassiveRXNFFailedOffset",r->nfFailureOffset);
    RXNUMBER("Ath9kPassiveRXIQAttempts",r->iqAttempts);
    RXNUMBER("Ath9kStationTXSubmitted",r->txSubmitted);
    RXNUMBER("Ath9kStationTXCompleted",r->txCompleted);
    RXNUMBER("Ath9kStationTXACKed",r->txACKed);
    RXNUMBER("Ath9kStationTXFailed",r->txFailed);
    RXNUMBER("Ath9kStationTXTimeouts",r->txTimeouts);
    RXNUMBER("Ath9kStationTXBatchLimit",r->txBatchLimit);
    RXNUMBER("Ath9kStationTXBatches",r->txBatches);
    RXNUMBER("Ath9kStationTXBatchFrames",r->txBatchFrames);
    RXNUMBER("Ath9kStationTXBatchHighWater",r->txBatchHighWater);
    RXNUMBER("Ath9kStationTXImmediateKicks",r->txImmediateKicks);
    RXNUMBER("Ath9kTXCompletionPollMs",r->txCompletionPollMs);
    setProperty("Ath9kTXCompletionTimerAttached",r->txTimerAttached);
    setProperty("Ath9kTXCompletionTimerArmed",r->txTimerArmed);
    RXNUMBER("Ath9kTXCompletionTimerCalls",r->txTimerCalls);
    RXNUMBER("Ath9kTXCompletionTimerArms",r->txTimerArms);
    RXNUMBER("Ath9kTXCompletionTimerFailures",r->txTimerFailures);
    RXNUMBER("Ath9kTXCompletionTimerNoProgress",r->txTimerNoProgress);
    RXNUMBER("Ath9kTXCompletionTimerIgnored",r->txTimerIgnored);
    RXNUMBER("Ath9kTXCompletionTimerTotalUs",r->txTimerTotalUs);
    RXNUMBER("Ath9kTXCompletionTimerMaxUs",r->txTimerMaxUs);
    RXNUMBER("Ath9kTXCompletionTimerMaxLatenessMs",r->txTimerMaxLatenessMs);
    RXNUMBER("Ath9kTXObservedBatches",r->txObservedBatches);
    RXNUMBER("Ath9kStationTXLiveExtensions",r->txLiveExtensions);
    RXNUMBER("Ath9kStationTXLiveExtendedFrames",r->txLiveExtendedFrames);
    RXNUMBER("Ath9kTXBatchObservedTotalUs",r->txBatchObservedTotalUs);
    RXNUMBER("Ath9kTXBatchObservedMaxUs",r->txBatchObservedMaxUs);
    const char *origins[]={"Direct","RXIRQ","RXTimer","TXTimer"};
    for(unsigned i=0;i<4;++i){char key[64];
        snprintf(key,sizeof(key),"Ath9kTXCompletionMPDUs%s",origins[i]);
        setProperty(key,static_cast<UInt64>(r->txMPDUCompletionsBySource[i]),64);
        snprintf(key,sizeof(key),"Ath9kTXCompletionStatuses%s",origins[i]);
        setProperty(key,static_cast<UInt64>(r->txStatusCompletionsBySource[i]),64);}
    setProperty("Ath9kStationTXCompletionMode",r->txCompletionPollMs?"irq-and-demand-tx-timer":"irq-and-shared-rx-watchdog");
    RXNUMBER("Ath9kStationTXLastBatchElapsedMs",r->txLastBatchElapsedMs);
    RXNUMBER("Ath9kStationTXMaxBatchElapsedMs",r->txMaxBatchElapsedMs);
    RXNUMBER("Ath9kStationTXInFlightDescriptors",r->txInFlight?r->txBatchCount-r->txBatchDone:0);
    setProperty("Ath9kStationTXDMAMode","immutable-legacy-batches");
    RXNUMBER("Ath9kStationDataRateKbps",r->station.htActive&&r->htRateControl.supported?r->htRateControl.bestKbps():LRC::kbps(r->station.dataRate));
    RXNUMBER("Ath9kStationControlRateKbps",LRC::kbps(r->station.txRate));
    RXNUMBER("Ath9kStationLastPrimaryRateRaw",r->lastPrimaryRate);
    RXNUMBER("Ath9kStationLastFinalRateRaw",r->lastFinalRate);
    RXNUMBER("Ath9kStationTXRetryEstimate",r->txRetryEstimate);
    RXNUMBER("Ath9kTXStatusCompletions",r->txStatusCompletions);
    RXNUMBER("Ath9kTXStatusRetryEstimate",r->txStatusRetryEstimate);
    setProperty("Ath9kTXDataFinalRateValid",r->dataFinalRateValid);
    RXNUMBER("Ath9kTXDataLastFinalRateRaw",r->lastDataFinalRate);
    setProperty("Ath9kTXFIFOProgrammed",r->txFIFO.programmed);
    RXNUMBER("Ath9kTXFIFOTriggerLevel",r->txFIFO.level);
    RXNUMBER("Ath9kTXFIFOTriggerBytes",unsigned(r->txFIFO.level)*64U);
    RXNUMBER("Ath9kTXFIFOTriggerPendingIncrements",r->txFIFO.pending);
    RXNUMBER("Ath9kTXFIFOConfigRaw",r->txFIFO.lastConfig);
    RXNUMBER("Ath9kTXFIFOLastUnderrunStatus",r->txFIFO.lastStatus);
    RXNUMBER("Ath9kTXFIFOUnderrunCompletions",r->txFIFO.underrunCompletions);
    RXNUMBER("Ath9kTXFIFOUnderruns",r->txFIFO.fifoUnderruns);
    RXNUMBER("Ath9kTXDataUnderruns",r->txFIFO.dataUnderruns);
    RXNUMBER("Ath9kTXDelimiterUnderruns",r->txFIFO.delimiterUnderruns);
    RXNUMBER("Ath9kTXFIFOPrograms",r->txFIFO.programs);
    RXNUMBER("Ath9kTXFIFOTriggerAdjustments",r->txFIFO.adjustments);
    RXNUMBER("Ath9kTXFIFOTriggerAtLimit",r->txFIFO.atLimit);
    RXNUMBER("Ath9kTXFIFOFailures",r->txFIFO.failures);
    RXNUMBER("Ath9kStationRateProbes",r->rateControl.probes);
    RXNUMBER("Ath9kStationRateProbeACKs",r->rateControl.probeACKs);
    RXNUMBER("Ath9kStationAPProbeRequests",r->station.probeRequests);
    RXNUMBER("Ath9kStationAPProbesACKed",r->station.probeACKed);
    RXNUMBER("Ath9kStationAPProbesWithoutACK",r->station.probeWithoutACK);
    RXNUMBER("Ath9kStationAPProbeResponses",r->station.probeResponses);
    RXNUMBER("Ath9kStationKeepaliveSent",r->keepaliveSent);
    RXNUMBER("Ath9kStationKeepaliveACKed",r->keepaliveACKed);
    RXNUMBER("Ath9kStationFallbackACKs",r->rateControl.fallbackACKs);
    RXNUMBER("Ath9kStationAirtimeBEUs",r->scheduler.airtimeUs[0]);
    RXNUMBER("Ath9kStationAirtimeBKUs",r->scheduler.airtimeUs[1]);
    RXNUMBER("Ath9kStationAirtimeVIUs",r->scheduler.airtimeUs[2]);
    RXNUMBER("Ath9kStationAirtimeVOUs",r->scheduler.airtimeUs[3]);
    RXNUMBER("Ath9kStationEthernetRXBytes",r->ethernetRXBytes);
    RXNUMBER("Ath9kStationEthernetTXBytes",r->ethernetTXBytes);
    RXNUMBER("Ath9kStationRXBitsPerSecond",r->rxBitsPerSecond);
    RXNUMBER("Ath9kStationTXBitsPerSecond",r->txBitsPerSecond);
    RXNUMBER("Ath9kNetworkNominalBitsPerSecond",networkNominalBitsPerSecond());
    setProperty("Ath9kStationRateControl",r->station.htActive?"ht20-sampling-multirate":r->useLegacyRateControl?"legacy-sampling-multirate":"legacy-simple");
    for(unsigned i=0;i<4;++i){char name[48];snprintf(name,sizeof(name),"Ath9kStationTXFinalSeries%u",i);
        setProperty(name,static_cast<UInt64>(r->txFinalSeries[i]),64);}
    for(unsigned i=0;i<4;++i){char name[48];snprintf(name,sizeof(name),"Ath9kTXStatusFinalSeries%u",i);
        setProperty(name,static_cast<UInt64>(r->txStatusFinalSeries[i]),64);}
    RXNUMBER("Ath9kStationTXAbortAttempts",r->txAbortAttempts);
    RXNUMBER("Ath9kStationTXAbortSucceeded",r->txAbortSucceeded);
    RXNUMBER("Ath9kStationTXStopFailures",r->txStopFailures);
    RXNUMBER("Ath9kStationTXStopFailedOffset",r->txStopReport.failedOffset);
    RXNUMBER("Ath9kStationTXStopLastEnabled",r->txStopReport.lastEnabled);
    RXNUMBER("Ath9kStationTXStopLastPending",r->txStopReport.lastPending);
    RXNUMBER("Ath9kStationTXStopNormalPolls",r->txStopReport.normalPolls);
    RXNUMBER("Ath9kStationTXStopAbortPolls",r->txStopReport.abortPolls);
    setProperty("Ath9kStationTXStopFailure",r->txStopReport.failure);
    setProperty("Ath9kStationTXStopQuietRestored",r->txStopReport.quietRestored);
    RXNUMBER("Ath9kWorkServiceCalls",r->serviceCalls);
    RXNUMBER("Ath9kWorkServiceTotalUs",r->serviceTotalUs);
    RXNUMBER("Ath9kWorkServiceMaxUs",r->serviceMaxUs);
    RXNUMBER("Ath9kWorkTXServiceMaxUs",r->txServiceMaxUs);
    RXNUMBER("Ath9kWorkRXDrainMaxUs",r->rxDrainMaxUs);
    RXNUMBER("Ath9kWorkCCMPEncryptCalls",r->ccmpEncryptCalls);
    RXNUMBER("Ath9kWorkCCMPEncryptTotalUs",r->ccmpEncryptTotalUs);
    RXNUMBER("Ath9kWorkCCMPDecryptCalls",r->ccmpDecryptCalls);
    RXNUMBER("Ath9kWorkCCMPDecryptTotalUs",r->ccmpDecryptTotalUs);
    RXNUMBER("Ath9kStationTXQueueHighWater",r->txQueueHighWater);
    RXNUMBER("Ath9kStationBeaconIntervalTU",r->station.beaconIntervalTU);
    RXNUMBER("Ath9kStationBeaconTimeoutMs",r->station.beaconTimeoutMs());
    setProperty("Ath9kStationERPProtection",r->station.erpProtection);
    setProperty("Ath9kStationShortPreamble",r->station.shortPreamble());
    const char *classes[]={"Data","EAPOL","Management"};
    for(unsigned kind=0;kind<3;++kind)for(unsigned i=0;i<LRC::count;++i){
        const auto &traffic=r->txRateTraffic[kind][i];
        if(!traffic.attempts&&!traffic.transportErrors&&!(r->rateControl.supported&(1U<<i)))continue;
        const uint64_t metrics[]={traffic.attempts,traffic.successes,traffic.attempts-traffic.successes,traffic.bytes,traffic.failedPackets,traffic.transportErrors};
        const char *names[]={"Attempts","ACKs","AttemptFailures","Bytes","FailedPackets","TransportErrors"};
        for(unsigned m=0;m<6;++m){char key[80];snprintf(key,sizeof(key),"Ath9kTX%sRate%u%s",classes[kind],LRC::kbps(LRC::codes[i]),names[m]);setProperty(key,static_cast<UInt64>(metrics[m]),64);}
        if(kind==0){char key[80];snprintf(key,sizeof(key),"Ath9kTXDataRate%uProbability1024",LRC::kbps(LRC::codes[i]));setProperty(key,static_cast<UInt64>(r->rateControl.stats[i].probability),32);}
    }
    const char *sizes[]={"Small","Medium","Large"};
    for(unsigned kind=0;kind<3;++kind)for(unsigned bucket=0;bucket<3;++bucket){
        const auto &s=r->txSizeTraffic[kind][bucket];
        const uint64_t values[]={s.attempts,s.successes,s.bytes,s.failedPackets,s.transportErrors};
        const char *names[]={"Attempts","ACKs","Bytes","FailedPackets","TransportErrors"};
        for(unsigned m=0;m<5;++m){char key[80];snprintf(key,sizeof(key),"Ath9kTX%sSize%s%s",classes[kind],sizes[bucket],names[m]);setProperty(key,static_cast<UInt64>(values[m]),64);}
    }
    setProperty("Ath9kHT20Requested",r->station.htRequested);
    setProperty("Ath9kHT20Active",r->station.htActive);
    setProperty("Ath9kHTShortGI",r->htRateControl.shortGI);
    setProperty("Ath9kHTTXBAActive",r->blockAck.tx.active);
    setProperty("Ath9kHTTXBAPending",r->blockAck.tx.pending);
    setProperty("Ath9kHTTXBADeclined",r->blockAck.tx.disabled);
    RXNUMBER("Ath9kHTPeerRXMCSMask",r->station.htPeer.rxMCS);
    RXNUMBER("Ath9kHTPeerMaxAggregateBytes",r->station.htPeer.maximumAggregate);
    RXNUMBER("Ath9kHTPeerMPDUDensity",r->station.htPeer.density);
    RXNUMBER("Ath9kHTPeerProtection",r->station.htPeer.protection);
    RXNUMBER("Ath9kHTBEcwMin",r->programmedBEcwMin);
    RXNUMBER("Ath9kHTBEcwMax",r->programmedBEcwMax);
    RXNUMBER("Ath9kHTBEaifs",r->programmedBEaifs);
    RXNUMBER("Ath9kHTBARequests",r->blockAck.requests);
    RXNUMBER("Ath9kHTBAResponses",r->blockAck.responses);
    RXNUMBER("Ath9kHTBADeclines",r->blockAck.declined);
    RXNUMBER("Ath9kHTRXSubframes",r->htRXSubframes);
    RXNUMBER("Ath9kHTRXAggregates",r->htRXAggregates);
    RXNUMBER("Ath9kHTRXAggregateDMABytes",r->htRXAggregateDMABytes);
    const auto rxParameters=r->station.config.htAMPDUParameters;
    RXNUMBER("Ath9kHTRXAMPDUParameters",r->station.htRequested?rxParameters:0);
    RXNUMBER("Ath9kHTRXMaxAggregateBytes",r->station.htRequested?((8192U<<(rxParameters&3U))-1U):0);
    RXNUMBER("Ath9kHTTXSubframes",r->htTXSubframes);
    RXNUMBER("Ath9kHTTXAggregates",r->htTXAggregates);
    RXNUMBER("Ath9kHTTXPartialBA",r->htTXPartialBA);
    RXNUMBER("Ath9kHTTXMissingBA",r->htTXNoBA);
    RXNUMBER("Ath9kHTTXRetried",r->htTXRetried);
    RXNUMBER("Ath9kHTTXWrongTID",r->htTXWrongTID);
    RXNUMBER("Ath9kHTTXNoBATIDIgnored",r->htTXNoBATIDIgnored);
    RXNUMBER("Ath9kHTTXFeedbackDiscarded",r->htTXFeedbackDiscarded);
    RXNUMBER("Ath9kHTTXInvalidFinalSeries",r->htTXInvalidFinalSeries);
    setProperty("Ath9kHTTXLastCompletionImageRead",r->htLastCompletionValid);
    if(r->htLastCompletionValid){
        RXNUMBER("Ath9kHTTXLastCompletionSlot",r->htLastCompletionSlot);
        RXNUMBER("Ath9kHTTXLastCompletionPlanUsed",r->htLastPlanUsed);
        RXNUMBER("Ath9kHTTXLastCompletionResetGeneration",r->htLastCompletionGeneration);
        for(unsigned i=0;i<10;++i){char key[64];snprintf(key,sizeof(key),"Ath9kHTTXLastCompletionStatus%u",i);
            setProperty(key,static_cast<UInt64>(r->htLastCompletion.status[i]),64);}
    }
    RXNUMBER("Ath9kHTRateProbes",r->htRateControl.probes);
    RXNUMBER("Ath9kHTRateProbeACKs",r->htRateControl.probeACKs);
    RXNUMBER("Ath9kHTReorderBuffered",r->reorder.buffered);
    RXNUMBER("Ath9kHTReorderReleased",r->reorder.released);
    RXNUMBER("Ath9kHTReorderDuplicates",r->reorder.duplicates);
    RXNUMBER("Ath9kHTReorderOld",r->reorder.old);
    RXNUMBER("Ath9kHTReorderTimeouts",r->reorder.timeouts);
    RXNUMBER("Ath9kHTReorderGaps",r->reorder.gaps);
    RXNUMBER("Ath9kHTReorderDiscarded",r->reorder.discarded);
    unsigned rxMask=0;for(unsigned i=0;i<16;++i)if(r->reorder.tids[i].active)rxMask|=1U<<i;
    RXNUMBER("Ath9kHTRXBATIDMask",rxMask);
    for(unsigned i=0;i<16;++i){const auto &s=r->txHTTraffic[i];
        const uint64_t values[]={s.attempts,s.successes,s.bytes,s.failedPackets,s.transportErrors,r->htRateControl.stats[i].probability};
        const char *names[]={"Attempts","ACKs","Bytes","FailedPackets","TransportErrors","Probability1024"};
        for(unsigned j=0;j<6;++j){char key[64];snprintf(key,sizeof(key),"Ath9kTXMCS%u%s",i,names[j]);setProperty(key,static_cast<UInt64>(values[j]),64);}
        char key[64];snprintf(key,sizeof(key),"Ath9kTXMCS%uFinalMPDUs",i);
        setProperty(key,static_cast<UInt64>(r->txDataFinalMCS[i]),64);
    }
    RXNUMBER("Ath9kStationEthernetRX",r->ethernetRX);
    RXNUMBER("Ath9kStationEthernetTX",r->ethernetTX);
    RXNUMBER("Ath9kStationForeignDataDrops",r->foreignDataDrops);
    RXNUMBER("Ath9kStationLinkUps",r->linkUps);
    RXNUMBER("Ath9kStationWPA2Authorizations",r->wpa2Authorizations);
    RXNUMBER("Ath9kStationLastAssociatedAID",r->lastAssociatedAID);
    RXNUMBER("Ath9kStationAID",r->station.aid);
    RXNUMBER("Ath9kStationLastAssociationStatus",r->station.status);
    RXNUMBER("Ath9kStationLastDisconnectReason",r->station.reason);
    RXNUMBER("Ath9kStationRejectedBeacons",r->station.rejected);
    RXNUMBER("Ath9kStationDataRateRaw",r->station.htActive&&r->htRateControl.supported?0x80+r->htRateControl.best:r->station.dataRate);
    RXNUMBER("Ath9kANIAdjustments",r->ani.changes);
    RXNUMBER("Ath9kANIOFDMLevel",r->ani.ofdm);
    RXNUMBER("Ath9kANICCKLevel",r->ani.cck);
    RXNUMBER("Ath9kANICycles",r->ani.cycles);
    RXNUMBER("Ath9kANIBusyCycles",r->ani.busy);
    RXNUMBER("Ath9kRecoveryAttempts",_recoveryAttempts);
    if(r->security){RXNUMBER("Ath9kStationCCMPReplayDrops",r->security->ccmp.replayErrors);
        RXNUMBER("Ath9kStationCCMPMICDrops",r->security->ccmp.micErrors);
        RXNUMBER("Ath9kStationCCMPUnicastMICDrops",r->security->ccmp.unicastMICFailures);
        RXNUMBER("Ath9kStationCCMPGroupMICDrops",r->security->ccmp.groupMICFailures);
        RXNUMBER("Ath9kStationCCMPUnicastAccepted",r->security->ccmp.unicastAccepted);
        RXNUMBER("Ath9kStationCCMPGroupAccepted",r->security->ccmp.groupAccepted);
        RXNUMBER("Ath9kStationCCMPMissingKeys",r->security->ccmp.missingKeys);}
    RXNUMBER("Ath9kCalibrationGeneration",_resetGeneration);
    RXNUMBER("Ath9kNFSanitizedSamples",_iqIntegratedReport.asyncIQ.nfHistory.sanitized);
    RXNUMBER("Ath9kIQValidAgeMs",_iqIntegratedReport.iqValid?
        r->lastServiceMs-_iqIntegratedReport.asyncIQ.report.iqLastCompleteMs:0ULL);
    RXNUMBER("Ath9kPassiveRXFrames",r->validFrames);
    RXNUMBER("Ath9kPassiveRXDescriptorErrors",r->errors);
    RXNUMBER("Ath9kPassiveRXCRCErrors",r->crcErrors);
    RXNUMBER("Ath9kPassiveRXPHYErrors",r->phyErrors);
    RXNUMBER("Ath9kPassiveRXDecryptErrors",r->decryptErrors);
    RXNUMBER("Ath9kPassiveRXMICErrors",r->micErrors);
    RXNUMBER("Ath9kPassiveRXFrameNotOK",r->frameNotOK);
    RXNUMBER("Ath9kPassiveRXLengthErrors",r->lengthErrors);
    RXNUMBER("Ath9kPassiveRXCorruptDescriptors",r->corruptDescriptors);
    RXNUMBER("Ath9kPassiveRXOtherDescriptorErrors",r->otherErrors);
    RXNUMBER("Ath9kPassiveRXMalformedFrames",r->malformed);
    RXNUMBER("Ath9kPassiveRXBeacons",r->beacons);
    RXNUMBER("Ath9kPassiveRXBSSCount",r->bssCount);
    RXNUMBER("Ath9kPassiveRXBSSOverflow",r->bssOverflow);
    RXNUMBER("Ath9kPassiveRXIRQCalls",r->irqCalls);
    RXNUMBER("Ath9kPassiveRXIRQEvents",r->irqEvents);
    RXNUMBER("Ath9kPassiveRXIRQOwned",r->irqOwned);
    RXNUMBER("Ath9kPassiveRXIRQSpurious",r->irqSpurious);
    RXNUMBER("Ath9kPassiveRXIRQUnclaimedStreak",r->irqUnclaimedStreak);
    RXNUMBER("Ath9kPassiveRXIRQObservedISR",r->irqObservedISR);
    RXNUMBER("Ath9kPassiveRXIRQDescriptorsConsumed",r->irqDescriptors);
    RXNUMBER("Ath9kPassiveRXWatchdogDescriptorsConsumed",r->watchdogDescriptors);
    RXNUMBER("Ath9kPassiveRXTimerContinuationDescriptors",r->timerContinuationDescriptors);
    RXNUMBER("Ath9kPassiveRXTimerWatchdogDescriptors",r->timerWatchdogDescriptors);
    RXNUMBER("Ath9kPassiveRXBudgetDeferrals",r->rxBudgetDeferrals);
    RXNUMBER("Ath9kPassiveRXContinuationBudget",R::rxContinuationBudget);
    RXNUMBER("Ath9kPassiveRXServiceBudgetMs",R::rxServiceBudgetMs);
    RXNUMBER("Ath9kPassiveRXIQTimerPolls",r->iqTimerPolls);
    RXNUMBER("Ath9kPassiveRXWatchdogPolls",r->polls);
    RXNUMBER("Ath9kPassiveRXLastISR",r->engine.lastISR);
    RXNUMBER("Ath9kPassiveRXObservedISR",r->engine.observedISR);
    RXNUMBER("Ath9kPassiveRXLastAsyncCause",r->engine.lastAsyncCause);
    RXNUMBER("Ath9kPassiveRXLastSyncCause",r->engine.lastSyncCause);
    RXNUMBER("Ath9kPassiveRXSyncErrors",r->engine.syncCause);
    RXNUMBER("Ath9kPassiveRXFailedOffset",r->engine.failedOffset);
    RXNUMBER("Ath9kPassiveRXFailureObserved",r->engine.failedObserved);
    RXNUMBER("Ath9kPassiveRXFailureExpected",r->engine.failedExpected);
    RXNUMBER("Ath9kPassiveRXFailureMask",r->engine.failedMask);
    RXNUMBER("Ath9kPassiveRXStartCommand",r->engine.startCommand);
    RXNUMBER("Ath9kPassiveRXStartDiagSW",r->engine.startDiag);
    RXNUMBER("Ath9kPassiveRXStartIER",r->engine.startIER);
    RXNUMBER("Ath9kPassiveRXLastMSI",r->engine.lastMSI);
    RXNUMBER("Ath9kPassiveRXStopCommand",r->engine.stopCommand);
    RXNUMBER("Ath9kPassiveRXStopObservation",r->engine.stopObservation);
    RXNUMBER("Ath9kPassiveRXStopDMAStatus",r->engine.stopDMAStatus);
#undef RXNUMBER
    OSDictionary *rates=OSDictionary::withCapacity(16);
    if (rates) {
        // Raw legacy hardware codes, not Mbps. Do not infer an IQ sample
        // merely from receiving a frame or from a particular rate code.
        for (unsigned i=0;i<256;++i) if (r->rateCounts[i]) {
            char key[5];snprintf(key,sizeof(key),"0x%02x",i);
            OSNumber *n=OSNumber::withNumber(r->rateCounts[i],64);
            if (n!=nullptr) {rates->setObject(key,n);n->release();}
        }
        setProperty("Ath9kPassiveRXRateCounts",rates);rates->release();
    }
    OSArray *list=OSArray::withCapacity(R::maximumBSS);
    if (!list) return;
    for (size_t i=0;i<r->bssCount;++i) {
        const auto &b=r->bss[i];char mac[18];
        snprintf(mac,sizeof(mac),"%02x:%02x:%02x:%02x:%02x:%02x",b.beacon.bssid[0],
            b.beacon.bssid[1],b.beacon.bssid[2],b.beacon.bssid[3],b.beacon.bssid[4],b.beacon.bssid[5]);
        OSDictionary *d=OSDictionary::withCapacity(8);if (!d) continue;
        OSString *ssid=OSString::withCString(b.beacon.printableSSID);
        OSString *bssid=OSString::withCString(mac);
        OSNumber *seen=OSNumber::withNumber(b.seen,32);
        OSNumber *channel=OSNumber::withNumber(b.beacon.channelPresent?b.beacon.channel:0,8);
        OSNumber *tuned=OSNumber::withNumber(b.frequencyMHz,16);
        OSNumber *rssi=OSNumber::withNumber(static_cast<uint8_t>(b.rssi),8);
        if (ssid) {d->setObject("SSID",ssid);ssid->release();}
        if (bssid) {d->setObject("BSSID",bssid);bssid->release();}
        if (seen!=nullptr) {d->setObject("Beacons",seen);seen->release();}
        if (channel!=nullptr) {d->setObject("AdvertisedChannel",channel);channel->release();}
        if (tuned!=nullptr) {d->setObject("TunedMHz",tuned);tuned->release();}
        auto *generation=OSNumber::withNumber(b.generation,32);
        auto *lastSeen=OSNumber::withNumber(b.lastSeenMs,64);
        if (generation!=nullptr) {d->setObject("ResetGeneration",generation);generation->release();}
        if (lastSeen!=nullptr) {d->setObject("LastSeenMs",lastSeen);lastSeen->release();}
        if (rssi!=nullptr) {d->setObject("RSSIIndicatorRaw",rssi);rssi->release();}
        d->setObject("RSSIValid",b.rssiValid?kOSBooleanTrue:kOSBooleanFalse);
        d->setObject("HiddenSSID",b.beacon.hiddenSSID?kOSBooleanTrue:kOSBooleanFalse);
        list->setObject(d);d->release();
    }
    setProperty("Ath9kPassiveRXNetworks",list);list->release();
}

void Ath9kPCIDevice::publishStationTXFailure(const char *reason,unsigned slot){
    auto *r=_passiveRX;if(!r||!r->lease)return;
    setProperty("Ath9kStationLastTXFailure",reason);
    const uint32_t regs[]={T::kTXCFG,0x0800,0x0840,0x0880,0x0a00,0x1000,0x1040,0x1080,0x1100,
        0x8000,0x8004,0x8008,0x800c,0x803c,0x8048,E::kIER,E::kIMR,E::kISR,0x0084,0x0088};
    uint32_t mask=0;
    for(unsigned i=0;i<sizeof(regs)/sizeof(regs[0]);++i){uint32_t value=0;char key[48];
        snprintf(key,sizeof(key),"Ath9kStationTXFailureReg%04x",regs[i]);
        if(passiveRead32(this,regs[i],&value)&&!Ath9k::AR9002RXPreflight::suspicious(value)){
            setProperty(key,static_cast<UInt64>(value),32);mask|=1U<<i;
        }else removeProperty(key);
    }
    setProperty("Ath9kStationTXFailureRegisterMask",static_cast<UInt64>(mask),32);
    if(slot==~0U)slot=r->txAggregate&&r->txBatchCount?r->txBatchCount-1:
        r->txBatchDone<r->txBatchCount?r->txBatchDone:0;
    const bool valid=slot<R::txHardwareSlots&&r->txMapped&&r->txCommand&&
        r->txCommand->readBytes(uint64_t(slot)*R::txSlotStride,&r->txFailureSnapshot,
            sizeof(r->txFailureSnapshot))==sizeof(r->txFailureSnapshot);
    setProperty("Ath9kStationTXFailureDescriptorValid",valid);
    setProperty("Ath9kStationTXFailureSlot",static_cast<UInt64>(slot),32);
    setProperty("Ath9kStationTXFailureResetGeneration",static_cast<UInt64>(_resetGeneration),32);
    if(valid){OSSynchronizeIO();const auto *d=&r->txFailureSnapshot;const auto c=T::complete(*d);
        setProperty("Ath9kStationTXFailureDone",c.done);
        setProperty("Ath9kStationTXFailureCorrupt",c.corrupt);
        setProperty("Ath9kStationTXFailureRateIndex",static_cast<UInt64>(c.rateIndex),32);
        setProperty("Ath9kStationTXFailureTID",static_cast<UInt64>(c.tid),32);
        setProperty("Ath9kStationTXFailureBA",c.baPresent);
        setProperty("Ath9kStationTXFailurePlanUsed",static_cast<UInt64>(r->txSlots[slot].rates.used),32);
        setProperty("Ath9kStationTXFailureDescriptorDMA",static_cast<UInt64>(r->txDescriptorDMAs[slot]),64);
        for(unsigned i=0;i<10;++i){char key[48];snprintf(key,sizeof(key),"Ath9kStationTXFailureStatus%u",i);
            setProperty(key,static_cast<UInt64>(d->status[i]),64);}
        for(unsigned i=0;i<4;++i){char key[64];
            snprintf(key,sizeof(key),"Ath9kStationTXFailurePlanRate%u",i);
            setProperty(key,static_cast<UInt64>(r->txSlots[slot].rates.series[i].rate),32);
            snprintf(key,sizeof(key),"Ath9kStationTXFailurePlanTries%u",i);
            setProperty(key,static_cast<UInt64>(r->txSlots[slot].rates.series[i].tries),32);}
    }else{
        for(unsigned i=0;i<10;++i){char key[48];snprintf(key,sizeof(key),"Ath9kStationTXFailureStatus%u",i);removeProperty(key);}
        const char *keys[]={"Ath9kStationTXFailureDone","Ath9kStationTXFailureCorrupt",
            "Ath9kStationTXFailureRateIndex","Ath9kStationTXFailureTID","Ath9kStationTXFailureBA",
            "Ath9kStationTXFailurePlanUsed","Ath9kStationTXFailureDescriptorDMA"};
        for(const char *key:keys)removeProperty(key);
        for(unsigned i=0;i<4;++i){char key[64];snprintf(key,sizeof(key),"Ath9kStationTXFailurePlanRate%u",i);removeProperty(key);
            snprintf(key,sizeof(key),"Ath9kStationTXFailurePlanTries%u",i);removeProperty(key);}
    }
}
