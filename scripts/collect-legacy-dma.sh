#!/bin/sh
# One allowlisted IORegistry snapshot, also usable after the radio stopped.
set -eu
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
if [ "$(uname -s)" != Darwin ]; then
    echo "Esta coleta exige macOS." >&2
    exit 1
fi
ioreg -r -l -w 0 -c Ath9kPCIDevice | awk -F '"' '
$2 ~ /^Ath9k(DriverVersion|Chipset|RadioBackend|AR9287SharedHALActive|ControlLastError|ControlPhase|RecoveryState|StationLink|DMABusMasterEnabled|DiagnosticResetGeneration)$/ ||
$2 ~ /^Ath9kIntegratedINI(Status|CalibrationResult|PowerCycleRequired|IQ(Valid|ElapsedMs|Timeouts|Completions|LastRaw|Snapshot(AGC|RXMask|CALMask|DiagSW|PHYActive|CalMode)))$/ ||
$2 ~ /^Ath9kFamily(Trace(Captures|Reason)|MACClockStalls|BB(Watchdogs|Status|Passive)|ClockPM|Kiwi(Eligible|CLKREQ|AWOW|AWOWEntries)|WoWPHY(Saved|Restores)|Osprey(Mode|Rows|Checks|Mismatch))$/ ||
$2 ~ /^Ath9kFamilyTX(BAR(Independent|Concurrent|BlockedUs)|Series(Trims|Caps|CandidateBytes|FullBytes)|Chain(Reductions|Fallbacks)|IndividualBAR|PreserveSeries)$/ ||
$2 ~ /^Ath9kFamilyTXQ(ueueSamples|ueueMisses|Valid|Reason|TimeMs|Generation|AC|STS|TXE|TXD|CBR|MISC|Ready|Shutdown|Observation|TSF)$/ ||
$2 ~ /^Ath9kFamily(MCIRealtime|HTExtendedHolds|ANIExpiries|TXSparseBA|TXLegacyRefills|HTBurstReductions|UAPSDRestarts|RXWindow(Bytes|PeakBytes|Frees|Failures)|DMAPoolBytes|WaitingForAP|APWaits|APReturns)$/ ||
$2 ~ /^Ath9kFamily(RoamOwner|UAPSDNegotiated|PowerSaveEnabled|PeriodicCalibrationRuns|PeriodicIQ(Active|Retries|Updated|Retained|Faults)|Calibration(RecoveryAttempts|Recoveries|LastRecoveryDurationMs)|NF(LastFailure|LoadTimeouts|MeasurementTimeouts)|BT(BlockedByASPM|WiringConfirmed|AntennaDiversity)|ASPMLinkActive|WoW(OEM|Forced))$/ ||
$2 ~ /^Ath9kFamily(PreservedResumes|PreservedSequences|PowerRestorations|RegulatoryNarrowings|HTBatchEstimates|HTRobustFallbacks|UAPSDFallbacks|PowerNapMs|PowerNaps|ResumeLinks|WoWUnknown|WoWPattern|WoWMagic|WoWBeacon|UAPSDPaused|ResumeLinkMs|GTKRekeyOffload|WoWUnavailable|WoWReasonValid|WoWReason|WoWTriggers|ProactiveRoams|DynAckIdleRestores|DynAckDeferrals|TXBAExpired|RXBAExpired|TXBARequestTimeouts|TXBALateResponses|TXBARenegotiations|TXBatchRadioLosses|TXAttemptClamps|TXGrouped|TXFinalSTBC|TXFinalSGI|TXFinalWide|TXBAHealthChecks|SurveyCycles|SurveyBusy|SurveyRX|SurveyTX|SurveyRejected|PowerDeferred|WoWFallbacks|SleepCount|ResumeCount|TXBatchRound0|TXUnconfirmedRound0|TXFinalNSS1|TXBatchRound1|TXUnconfirmedRound1|TXFinalNSS2|TXBatchRound2|TXUnconfirmedRound2|TXFinalNSS3|TXBatchUpTo4|TXBatchUpTo8|TXBatchUpTo16|TXBatchUpTo32|TXBatchTID0|TXInvalidBATID0|TXBatchTID1|TXInvalidBATID1|TXBatchTID2|TXInvalidBATID2|TXBatchTID3|TXInvalidBATID3|TXBatchTID4|TXInvalidBATID4|TXBatchTID5|TXInvalidBATID5|TXBatchTID6|TXInvalidBATID6|TXBatchTID7|TXInvalidBATID7|TXWrongBATID|IRQCST|IRQGTT|IRQTXTimeouts|PowerEntries|PowerExits|PowerDozes|PowerWakes|UAPSDTriggers|UAPSDEOSP|UAPSDTimeouts)$/ ||
$2 ~ /^Ath9kFamily(TX(CompleteBA|EmptyBA|NoValidBA|AggregateTransport|FailedAggregates|BudgetUs|RetryBudgetUs)|LoadValid|Congested|OtherBusyPct|LoadTransitions|PowerReductions|JoinPowerRetries|ChannelSwitch(es|Pending|Resuming)|Thermal(Updates|Skipped|Mask|Raw)|PowerCeilingTwiceDb|DescriptorCeilingTwiceDb|AntennaSamples|AntennaSkipped|DynAckMeanUs|DynAckJitterUs)$/ ||
$2 ~ /^Ath9kFamily(DynAck(Active|TimeoutUs|Samples|Updates)|DFSObservation(Channel|Ms)?|WoW(Armed|Reason|Triggers)|AssociationSerial|HTProbes|HTProbeACKs|TXProbeSkips|TXAverageAggregateBytes|TXRetryAggregateMPDUs|TXAggregateMPDUs|TXAggregateRetries|TXAggregateDrops|TXBatchReductions|TXBatchIncreases|TXRetryLimitDrops|TXRetryQueueDrops|TXRetrySessionDrops|TXPartialBA|TXBARs|TXBARFailures|RXDMAAssembled|RXBudgetHits|RXTimeBudgetHits|Channel|ProgrammedWidthMHz|IRQMode|DMAFormat|DMAActive|BuffersRetained|HALResetErrno|LastFailedRegister|CalibrationReady|StationReady|LastDMAServiceFailure|TXCompleted|TXErrors|TXInFlight|TXTimeouts|RXErrors|RXDMAInvalid|RXDescriptors|RXDrainPeak|RXLostDone)$/ ||
$2 ~ /^Ath9kFamily(IRQTXTimeouts|IRQGTT|IRQCST|IRQGTTChecks|RetryPending|RetryDueMs|LastRetryReason|DelayedAttempts|HTStreamFallbacks|ASPM(Enabled|Bridge|Endpoint|Conflict)|MCI(Active|Messages|Updates)|RXCRC|RXPHY|TX(ContradictoryBA|MissingBA|NoACKs|Underruns|TransportErrors|STBCPlans|STBCDisabled|AMPDUDisabled|Aggregates|LegacyDoubleBatches|LegacySingleBatch|LegacyFallbackGeneration|AggregateDepth|MaxAggregateMPDUs|AggregateDepthFallbacks|RecoveryAttempts|ExtraRecoveryAttempts|Recoveries|Stall(Linked|Chains|FinalDone|Generation|Queue|Members|AgeMs|Backlog|Rate|STBC|Control|Valid|Pending|Enabled|Done|Position)))$/ ||
$2 ~ /^Ath9kFamily(LastCalibrationErrno|InitialCal(Stage|IQDeferred|IQStopped|Generation|ElapsedMs|RXSeen|NFSamples|IQStarts|ADCStarts|Retries|InvalidIQ|AGC|Timing4|Mode|PHY|DiagSW|ValidMask|NFRefreshes|TriggerAGC|FirstTimeoutAGC|FirstTimeoutTiming|RXMask|CalMask|RXFrames|IQCCK|IQOFDM|IQHT|Timeouts))$/ ||
$2 ~ /^Ath9kFamily[RT]XStatus(ReadRetries|Recovered|Deferred|Busy|InvalidRecords|Fault(Index|Done|RecordRead|RecordDone|Confirm|Generation|SeriesMask|Queue|NoACK)?)$/ {
    if ($2 == "Ath9kDriverVersion") found=1
    print
}
END { if (!found) exit 1 }' || {
    echo "Nenhuma Ath9kMac com versão publicada no IORegistry." >&2
    exit 1
}
