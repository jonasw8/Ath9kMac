// Members of Ath9kFamilyStation. All access is serialized on the work loop.
// A slot is a relative ring index, never a DMA address or packet sequence.
struct Event {
    uint64_t ms;
    uint32_t generation;
    uint16_t slot;
    uint8_t kind,ac,tid,members,acked,retries,rate,status;
};
struct EventLog {
    Event entries[64]={};
    unsigned head=0,count=0;
    void add(Event event){
        entries[head]=event;
        head=(head+1U)&63U;
        if(count<64)++count;
    }
    const Event &at(unsigned n)const{return entries[(head+64U-count+n)&63U];}
} events,frozenEvents;
enum EventType:uint8_t { Submit=1,Complete=2,Receive=3,Failure=4,SendBAR=5,FinishBAR=6 };
char traceText[6144]={},traceReason[80]={};
bool traceLatched=false,traceDirty=false,traceLive=false;
uint64_t traceCaptures=0,traceNext=0;
uint64_t barIndependent=0,barConcurrent=0,barBlockedUs=0,barWaitStart=0;
uint64_t seriesTrims=0,seriesCaps=0,seriesCandidateBytes=0,seriesFullBytes=0;
bool preserveSeries=true,individualBAR=true,adaptiveChains=false;
uint8_t strongRuns=0;
uint64_t strongAt=0,chainFallbacks=0;
struct StallProbe {
    uint64_t start=0,rx=0,tx=0,last=0;
    uint32_t generation=0,tsf=0,obs=0;
    uint8_t samples=0;
    void sample(uint64_t nowMs,uint64_t since,uint32_t gen,uint64_t received,uint64_t sent,
                uint32_t clock,uint32_t observation){
        if(!samples||start!=since||generation!=gen||rx!=received||tx!=sent||
           tsf!=clock||obs!=observation||nowMs<last){
            *this={since,received,sent,nowMs,gen,clock,observation,1};
        }else if(nowMs-last>=300){
            last=nowMs;
            if(samples<3)++samples;
        }
    }
} probes[AthFamilyTxQueues];
struct QueueFault {
    AthFamilyQueueSnapshot regs={};
    uint64_t time=0;
    uint32_t generation=0;
    unsigned ac=0;
    bool valid=false,stoppedClock=false;
    const char *classification="none";
} queueFault;
uint64_t clockStalls=0,bbWatchdogs=0,bbPassive=0,queueSamples=0,queueMisses=0;
uint32_t lastBBStatus=0;
void recordTXEvent(EventType type,uint64_t t,unsigned ac,unsigned index,const ActiveTX &active,
                   unsigned acked=0,const AthFamilyTX *feedback=nullptr){
    const auto series=feedback&&feedback->finalSeries<4?feedback->finalSeries:0U;
    const bool bar=active.barTID<8;
    const auto kind=bar?(feedback?FinishBAR:SendBAR):type;
    events.add({t,owner._resetGeneration,uint16_t(index),kind,uint8_t(ac),bar?active.barTID:active.tid,
                active.members,uint8_t(acked),feedback?feedback->retries:active.retries,
                active.descriptor.rates[series],uint8_t(feedback?feedback->errors:0)});
}
void freezeTrace(const char *reason){
    if(traceLatched)return;
    traceLatched=traceDirty=true;
    events.add({now(),owner._resetGeneration,0,Failure,255,16,0,0,0,0,0});
    frozenEvents=events;
    snprintf(traceReason,sizeof(traceReason),"%s",reason);
    ++traceCaptures;
}
void publishTrace(const EventLog &log,const char *key){
    size_t used=0;
    traceText[0]=0;
    for(unsigned i=0;i<log.count;++i){
        const auto &e=log.at(i);
        const int n=snprintf(traceText+used,sizeof(traceText)-used,
            "%s%llu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",i?"|":"",
            (unsigned long long)e.ms,unsigned(e.generation),unsigned(e.kind),unsigned(e.ac),
            unsigned(e.tid),unsigned(e.slot),unsigned(e.members),unsigned(e.acked),
            unsigned(e.retries),unsigned(e.rate),unsigned(e.status));
        if(n<0||size_t(n)>=sizeof(traceText)-used){traceText[used]=0;break;}
        used+=size_t(n);
    }
    owner.setProperty(key,traceText);
}
bool regularTX()const{
    return authorizedLink&&station.htActive&&phase==Ath9kConnected&&!leaving&&!txLeaving&&
        !scan&&!scanTX&&!retune&&!csaPending&&!csaQuiet&&!csaResuming&&!dfs.home&&
        !psWindow&&!ps.blocksData()&&!servicePeriod&&background.phase==Visit::None&&
        !(external&&external->active)&&(!security||!security->pairRekey);
}
bool activeBAR()const{
    for(const auto &q:txQueues)if(q.used&&q.slots[q.head].barTID<8)return true;
    return false;
}
void measureBAR(bool blocked){
    if(blocked&&!barWaitStart)barWaitStart=workClockUs();
    if(!blocked&&barWaitStart){
        const auto t=workClockUs();
        if(t>=barWaitStart)barBlockedUs+=t-barWaitStart;
        barWaitStart=0;
    }
}
bool strongLink(uint64_t t)const{
    return adaptiveChains&&board.enhanced&&board.txChains==7&&owner._chip->deviceID==0x0030&&
        regularTX()&&ani.beaconRSSIValid&&ani.beaconRSSI>=35&&peerSignalAt&&
        t>=peerSignalAt&&t-peerSignalAt<=1000;
}
void chainResult(const ActiveTX &active,const AthFamilyTX &feedback,unsigned acked,uint64_t t){
    if(!adaptiveChains||active.control||!active.ht.used||active.descriptor.noAck)return;
    if(!strongLink(t)||acked!=active.members||feedback.errors||feedback.finalSeries||feedback.retries||active.retries){
        if(strongRuns>=16)++chainFallbacks;
        strongRuns=0;strongAt=0;
    }else if(!active.ht.probe){
        if(t<strongAt||t-strongAt>1000)strongRuns=0;
        if(strongRuns<16)++strongRuns;
        strongAt=t;
    }
}
// No extra MMIO on the normal path. Take two separated samples of the
// clock/OBS only when progress is already late. The ordinary watchdog
// still owns the timeout and the recovery budget.
void probeStall(unsigned ac,uint64_t t){
    const auto &q=txQueues[ac];
    auto &p=probes[ac];
    if(!q.used||t<q.progressAt+450||!regularTX()||!armed||!running){
        p.samples=0;return;
    }
    if(p.samples&&p.start==q.progressAt&&t<p.last+350)return;
    uint32_t clock=0,obs=0;
    if(!accessible()||!ath_family_queue_clock(hal,&clock,&obs)){p.samples=0;return;}
    p.sample(t,q.progressAt,owner._resetGeneration,rxDescriptors,txDone,clock,obs);
}
void captureQueue(unsigned ac,uint64_t t,bool readable){
    auto &fault=queueFault;
    fault={};fault.ac=ac;fault.time=t;fault.generation=owner._resetGeneration;
    fault.valid=readable&&armed&&running&&!psWindow&&accessible()&&
        ath_family_queue_snapshot(hal,uint8_t(ac),&fault.regs);
    if(!fault.valid){++queueMisses;fault.classification="unavailable";return;}
    ++queueSamples;
    auto &p=probes[ac];
    const auto &x=fault.regs;
    p.sample(t,txQueues[ac].progressAt,owner._resetGeneration,rxDescriptors,txDone,x.tsf,x.observation);
    if(!(x.enabled&(1U<<ac))||(x.disabled&(1U<<ac)))fault.classification="queue-disabled";
    else if(p.samples>=3&&regularTX()&&(x.status&3U)){
        ++clockStalls;fault.stoppedClock=true;fault.classification="clock-no-progress";
        lastHealthFault="family-mac-clock-stall";
    }else fault.classification="tx-no-progress";
}
void publishDiagnostics(){
    if(traceDirty){
        publishTrace(frozenEvents,"Ath9kFamilyTraceFrozen");
        owner.setProperty("Ath9kFamilyTraceReason",traceReason);
        traceDirty=false;
    }
    if(traceLive&&running&&now()>=traceNext){
        publishTrace(events,"Ath9kFamilyTraceLive");traceNext=now()+1000;
    }
    owner.setProperty("Ath9kFamilyTraceCaptures",traceCaptures,64);
    owner.setProperty("Ath9kFamilyTXBARIndependent",barIndependent,64);
    owner.setProperty("Ath9kFamilyTXBARConcurrent",barConcurrent,64);
    owner.setProperty("Ath9kFamilyTXBARBlockedUs",barBlockedUs,64);
    owner.setProperty("Ath9kFamilyTXSeriesTrims",seriesTrims,64);
    owner.setProperty("Ath9kFamilyTXSeriesCaps",seriesCaps,64);
    owner.setProperty("Ath9kFamilyTXSeriesCandidateBytes",seriesCandidateBytes,64);
    owner.setProperty("Ath9kFamilyTXSeriesFullBytes",seriesFullBytes,64);
    owner.setProperty("Ath9kFamilyTXPreserveSeries",preserveSeries);
    owner.setProperty("Ath9kFamilyTXIndividualBAR",individualBAR);
    owner.setProperty("Ath9kFamilyTXQueueSamples",queueSamples,64);
    owner.setProperty("Ath9kFamilyTXQueueMisses",queueMisses,64);
    owner.setProperty("Ath9kFamilyMACClockStalls",clockStalls,64);
    owner.setProperty("Ath9kFamilyBBPassive",bbPassive,64);
    owner.setProperty("Ath9kFamilyBBStatus",lastBBStatus,32);
    owner.setProperty("Ath9kFamilyBBWatchdogs",bbWatchdogs,64);
    const auto &q=queueFault;
    if(q.time){
        owner.setProperty("Ath9kFamilyTXQValid",q.valid);
        owner.setProperty("Ath9kFamilyTXQReason",q.classification);
        owner.setProperty("Ath9kFamilyTXQTimeMs",q.time,64);
        owner.setProperty("Ath9kFamilyTXQGeneration",q.generation,32);
        owner.setProperty("Ath9kFamilyTXQAC",q.ac,8);
        owner.setProperty("Ath9kFamilyTXQSTS",q.regs.status,32);
        owner.setProperty("Ath9kFamilyTXQTXE",q.regs.enabled,32);
        owner.setProperty("Ath9kFamilyTXQTXD",q.regs.disabled,32);
        owner.setProperty("Ath9kFamilyTXQCBR",q.regs.cbr,32);
        owner.setProperty("Ath9kFamilyTXQMISC",q.regs.misc,32);
        owner.setProperty("Ath9kFamilyTXQReady",q.regs.ready,32);
        owner.setProperty("Ath9kFamilyTXQShutdown",q.regs.shutdown,32);
        owner.setProperty("Ath9kFamilyTXQObservation",q.regs.observation,32);
        owner.setProperty("Ath9kFamilyTXQTSF",q.regs.tsf,32);
    }
    AthFamilyProfiles profiles={};
    ath_family_profiles(hal,&profiles);
    owner.setProperty("Ath9kFamilyKiwiCLKREQ",profiles.clkreq);
    owner.setProperty("Ath9kFamilyKiwiAWOW",profiles.awow);
    owner.setProperty("Ath9kFamilyKiwiAWOWEntries",profiles.awowEntries,32);
    owner.setProperty("Ath9kFamilyWoWPHYSaved",profiles.wowSaved);
    owner.setProperty("Ath9kFamilyWoWPHYRestores",profiles.wowRestores,32);
    owner.setProperty("Ath9kFamilyOspreyChecks",profiles.iniChecks,32);
    owner.setProperty("Ath9kFamilyOspreyMismatch",profiles.iniMismatch,32);
    owner.setProperty("Ath9kFamilyOspreyMode",profiles.iniMode,8);
    owner.setProperty("Ath9kFamilyOspreyRows",profiles.iniCount,8);
    owner.setProperty("Ath9kFamilyTXChainReductions",profiles.chainReductions,32);
    owner.setProperty("Ath9kFamilyTXChainFallbacks",chainFallbacks,64);
}
