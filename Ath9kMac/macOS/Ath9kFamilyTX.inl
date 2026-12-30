// Included once after the private station class in Ath9kPCIFamilies.cpp.

inline bool Ath9kFamilyStation::queueFrame(const uint8_t *bytes,size_t n,bool management,bool authorize,bool eapol,
                bool leave,bool hardwareCCMP)
{
    if(!n||n>sizeof(frame)||txCount>=kPendingLimit)return false;
    if(dfs.home&&(n<24||!Station::equal(bytes+4,station.config.bssid,6)||
       (bytes[0]&0xfcU)==0x40))return false;
    auto &tx=queuedTX(txCount);
    memcpy(tx.bytes,bytes,n);
    tx.length=uint16_t(n);tx.retries=0;tx.management=management;tx.authorize=authorize;tx.eapol=eapol;
    tx.leave=leave;tx.hardwareCCMP=hardwareCCMP;tx.powerNotice=0;
    tx.needsCCMP=tx.mergeable=false;
    tx.externalKind=0;tx.externalCookie=0;
    ++txCount;return true;
}

inline bool Ath9kFamilyStation::readEDMATXStatus(size_t offset,uint8_t &ac,bool &ready)
{
    ready=false;
    uint32_t done=0,info=0,recordDone=0;
    const char *reason=nullptr;
    bool recordRead=false,unexpectedQueue=false;
    for(unsigned attempt=0;attempt<kTXStatusReadAttempts;++attempt){
        if(attempt)++txStatusReadRetries;
        recordRead=unexpectedQueue=false;
        if(dma->readBytes(offset+AthFamilyTxDoneOffset,&done,sizeof(done))!=sizeof(done))
            return dmaFault("family-tx-status-read");
        const auto publication=ath_family_tx_done(hal,done,&reason);
        if(publication==AthFamilyPending)return true;
        if(publication==AthFamilyFault)continue;

        // Read ownership before the body, where the NIC writes the
        // vendor, queue and completion details before publishing DONE.
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(dma->readBytes(offset,snapshot,AthFamilyTxStatusBytes)!=AthFamilyTxStatusBytes)
            return dmaFault("family-tx-status-reread");
        memcpy(&info,snapshot,sizeof(info));
        memcpy(&recordDone,snapshot+AthFamilyTxDoneOffset,sizeof(recordDone));
        recordRead=true;
        if(recordDone!=done){
            reason="done-word-changed";
            continue;
        }
        if(ath_family_tx_peek(hal,snapshot,&ac,&reason)!=AthFamilyComplete)continue;
        if(ac>=AthFamilyTxQueues||!txQueues[ac].chains){
            reason="queue-without-tx";
            unexpectedQueue=true;
            continue;
        }
        ready=true;
        return true;
    }
    // Leave the entry and its TX buffers owned by the device until a
    // verified stop. Retain the sample across the subsequent reset.
    ++txStatusInvalidRecords;
    if(board.ar9485&&ar9485AggregateDepth>1){
        ar9485AggregateDepth=1;
        ++txAggregateDepthFallbacks;
    }
    owner.setProperty("Ath9kFamilyTXStatusFault",reason?reason:"invalid-status");
    owner.setProperty("Ath9kFamilyTXStatusFaultIndex",txStatusIndex,32);
    owner.setProperty("Ath9kFamilyTXStatusFaultDone",done,32);
    owner.setProperty("Ath9kFamilyTXStatusFaultRecordRead",recordRead);
    owner.setProperty("Ath9kFamilyTXStatusFaultInfo",recordRead?info:0,32);
    owner.setProperty("Ath9kFamilyTXStatusFaultRecordDone",recordRead?recordDone:0,32);
    owner.setProperty("Ath9kFamilyTXStatusFaultGeneration",owner._resetGeneration,32);
    return dmaFault(unexpectedQueue?"family-tx-status-unexpected-queue":"family-tx-status-invalid");
}

inline bool Ath9kFamilyStation::harvest(uint64_t t)
{
    const size_t bytes=board.enhanced?size_t(AthFamilyTxStatusBytes):kDescriptorBytes;
    while(txInFlight){
        AthFamilyTX feedback={};
        const auto offset=kStatusRing+txStatusIndex*AthFamilyTxStatusBytes;
        uint8_t ac=0;
        if(board.enhanced){
            bool ready=false;
            if(!readEDMATXStatus(offset,ac,ready))return false;
            if(!ready)break;
        }else{
            bool found=false;
            for(unsigned i=0;i<AthFamilyTxQueues;++i){
                ac=uint8_t((nextLegacyAC+i)%AthFamilyTxQueues);
                const auto &q=txQueues[ac];
                if(!q.chains)continue;
                const auto n=q.slots[q.head].members;
                // The legacy HAL waits for TXE and pending count to clear.
                // Each aggregate has a separate tail status and BA bitmap.
                if(!n||n>q.used||q.chains>kTXAggregateDepth||
                   (q.chains==1?n!=q.used:(n<2||q.aggregates!=2||q.used-n<2||
                    q.slots[q.index(n)].members!=q.used-n)))
                    return dmaFault("family-legacy-chain-ownership");
                const auto &plan=q.slots[q.head].descriptor;
                if(plan.ac!=ac)return dmaFault("family-legacy-tx-queue-mismatch");
                const auto slot=ac*kTXDescriptorsPerQueue+q.index(n-1);
                const auto progress=readLegacyStatus(slot,&plan);
                if(progress==LegacyRead::Fault)return false;
                if(progress!=LegacyRead::Complete)continue;
                // Let the HAL check QSTS/TXE exactly once for this snapshot.
                // DONE may precede the queue becoming idle, even for a probe.
                const auto result=ath_family_tx_complete(hal,snapshot,&plan,&feedback);
                if(result==AthFamilyPending){++txStatusBusy;continue;}
                if(result!=AthFamilyComplete)return dmaFault("family-legacy-tx-decode");
                found=true;nextLegacyAC=(ac+1)%AthFamilyTxQueues;break;
            }
            if(!found)break;
        }
        auto &queue=txQueues[ac];
        const auto activeIndex=queue.head;
        const auto &active=queue.slots[activeIndex];
        if(board.enhanced){
            if(ath_family_tx_complete(hal,snapshot,&active.descriptor,&feedback)!=AthFamilyComplete)
                return dmaFault("family-tx-completion-invalid");
            memset(snapshot,0,bytes);
            if(dma->writeBytes(offset,snapshot,bytes)!=bytes)return dmaFault("family-tx-status-release");
            OSSynchronizeIO();
            txStatusIndex=(txStatusIndex+1)%AthFamilyTxStatusCount;
        }
        const unsigned members=active.members;
        if(!members||members>queue.used||members>txInFlight)return dmaFault("family-tx-completion-members");
        const bool transport=feedback.errors&~AthFamilyTXNoACK;
        if(dyn.active&&members==1&&active.ht.used&&!active.descriptor.noAck&&
           feedback.acked&&!feedback.errors&&!feedback.blockAck&&!feedback.finalSeries&&!feedback.retries)
            dyn.feed(true,feedback.timestamp+active.descriptor.duration[0],t);
        if(!transport)chargeAirtime(ac,active,feedback);
        const bool wrongTID=feedback.blockAck&&
            ((members>1&&feedback.baTID!=active.tid)||(active.barTID<8&&feedback.baTID!=active.barTID));
        if(wrongTID)++txWrongBATID;
        unsigned acknowledged=feedback.acked&&!wrongTID?1U:0U;
        if(members>1){
            if(!txAggregatesInFlight||!queue.aggregates||
               !completeAggregate(ac,queue,feedback,transport,acknowledged,t))
                return dmaFault("family-tx-block-ack-completion");
            --queue.aggregates;
            --txAggregatesInFlight;
        }else if(active.retries&&!acknowledged){
            const bool retryAllowed=!transport&&retryBlockAckReady(active.tid);
            const bool exhausted=active.retries>=kTXAggregateRetries;
            if(retryAllowed&&!exhausted&&txCount<kQueueSize){
                if(!retryTXMember(ac,activeIndex,active))return dmaFault("family-tx-retry-buffer");
            }else{
                ++txAggregateDrops;
                if(!retryAllowed)++txRetrySessionDrops;
                else if(exhausted)++txRetryLimitDrops;
                else ++txRetryQueueDrops;
                if(!retryAllowed||!exhausted||!queueBAR(queue,active,(active.sequence+1U)&4095U))
                    endTXBlockAck(active.tid,t);
            }
        }
        txInFlight-=members;
        queue.used-=members;
        --queue.chains;
        if(!queue.chains)queue.linkedPair=false;
        queue.head=queue.used?queue.index(members):0;
        queue.progressAt=t;
        consecutiveGTT=0;
        txDone+=members;
        recordTXEvent(Complete,t,ac,activeIndex,active,acknowledged,&feedback);
        chainResult(active,feedback,acknowledged,t);
        if(active.barTID<8&&!activeBAR())measureBAR(false);
        txACCompleted[ac]+=members;
        const bool ack=acknowledged!=0;
        if(transport)++txTransportErrors;
        if(feedback.errors&AthFamilyTXUnderrun)++txUnderruns;
        if(feedback.errors&AthFamilyTXFiltered)++txFiltered;
        if(acknowledged<members&&!active.descriptor.noAck){
            txErrors+=members-acknowledged;
            if(!transport)txNoACKs+=members-acknowledged;
        }
        if(active.barTID<8&&!ack){
            ++txBARFailures;
            endTXBlockAck(active.barTID,t);
        }
        if(authorizedLink&&ack&&!active.control&&!active.descriptor.noAck){
            const auto series=feedback.finalSeries;
            const auto kbps=Ath9k::HT20::frameRateKbps(active.descriptor.rates[series],
                active.descriptor.sgiSeries&(1U<<series),active.descriptor.wideSeries&(1U<<series));
            if(kbps)linkTXRateKbps=kbps;
        }
        if(!transport&&!wrongTID&&!(feedback.blockAck&&!feedback.acked)&&!active.control&&!active.descriptor.noAck){
            if(active.ht.used&&active.ht.series[feedback.finalSeries].rate==active.descriptor.rates[feedback.finalSeries]){
                const auto j=feedback.finalSeries;
                const auto mcs=active.ht.series[j].rate&31U;
                if(mcs<24)++txHTCompletions[mcs/8];
                if(active.descriptor.stbcSeries&(1U<<j))++txFinalSTBC;
                if(active.descriptor.sgiSeries&(1U<<j))++txFinalSGI;
                if(active.descriptor.wideSeries&(1U<<j))++txFinalWide;
                if(!htRates.feedbackBatch(active.ht,feedback.finalSeries,acknowledged,members,feedback.retries,t,active.retries!=0,&delivery))
                    return dmaFault("family-tx-rate-feedback");
            }else station.rateFeedback(ack,feedback.retries);
        }
        if(active.authorize&&ack&&security&&security->waitingM4ACK&&station.phase==Station::Phase::Associated){
            security->waitingM4ACK=false;security->authorized=true;
        }
        if(active.leave){
            owner.setProperty("Ath9kDisconnectTXStatus",ack?"acked":"no-ack");
            txLeaving=false;
            leaveDeadline=t;
        }
        if(active.control)txControlActive=false;
        if(active.descriptor.paprdMask&&
           !ath_family_paprd_finish(hal,active.descriptor.paprdMask,!transport))
            return dmaFault("family-paprd-completion");
        if(active.externalKind&&!externalTXComplete(ac,activeIndex,active,ack))return false;
        if(active.powerNotice==3||active.powerNotice==4){
            ps.completed(active.powerNotice==3?FamilyPS::Null::Enter:FamilyPS::Null::Exit,ack,t);
            if(!ack||active.powerNotice==4)servicePeriod=false;
        }else if(active.powerNotice==5){
            if(!ack&&servicePeriod){servicePeriod=false;ps.exitNeeded=true;triggerFailed(t);}
        }else if(active.powerNotice){
            background.completion=true;
            background.ack=ack;
        }
        if(feedback.errors&(AthFamilyTXDescriptor|AthFamilyTXExpired)){
            recoverRuntime(Recovery::TX,"family-tx-descriptor-or-timer");
            return true;
        }
    }
    for(unsigned ac=0;ac<AthFamilyTxQueues;++ac){
        const auto &queue=txQueues[ac];
        if(queue.used&&t>=queue.progressAt+kTXStallMs){
            ++txTimeouts;
            const bool changed=(shared9287||adaptiveLegacy)&&observeLegacyStall(ac,t);
            if(!(shared9287||adaptiveLegacy))captureQueue(ac,t,true);
            else if(!lastTXStall.valid)captureQueue(ac,t,false);
            recoverRuntime(Recovery::TX,queueFault.stoppedClock?
                "family-mac-clock-stall":"family-tx-no-progress",changed,true);
            return true;
        }
        if(queue.used)probeStall(ac,t);
    }
    return true;
}

inline bool Ath9kFamilyStation::retryBlockAckReady(unsigned tid) const
{
    return tid<8&&blockAck.transmit(tid).active&&blockAckReady()&&!csaQuiet&&!retune;
}

inline bool Ath9kFamilyStation::retryTXMember(uint8_t ac,unsigned index,const ActiveTX &slot)
{
    // TX status returned ownership of the buffer. Preserve the sequence,
    // payload and, for CCMP, the original PN and MIC.
    const size_t padded=slot.length+2;
    const size_t offset=kTXBuffer+(unsigned(ac)*kTXDescriptorsPerQueue+index)*kBufferBytes;
    if(padded<28||padded>sizeof(frame)||dma->readBytes(offset,frame,padded)!=padded)return false;
    OSSynchronizeIO();
    memmove(frame+26,frame+28,padded-28);
    frame[1]|=0x08U;
    prependTX(frame,slot.length,false);
    queuedTX().retries=uint8_t(slot.retries+1);
    queuedTX().hardwareCCMP=slot.descriptor.hardwareCCMP;
    ++txAggregateRetries;
    return true;
}

inline void Ath9kFamilyStation::endTXBlockAck(unsigned tid,uint64_t t)
{
    if(tid>=8||!blockAck.transmit(tid).active)return;
    auto &agreement=blockAck.transmit(tid);
    agreement=Ath9k::BlockAck::TX();
    agreement.retryAfter=t+1000;
    if(txCount>=kQueueSize)pendingTXDelete|=uint16_t(1U<<tid);
    else if(blockAckReady()){
        const auto header=station.header(frame,sizeof(frame),0xd0);
        Ath9k::BlockAck::State::deletion(frame+header,tid,true);
        prependTX(frame,header+6,true);
    }
}

inline bool Ath9kFamilyStation::queueBAR(const TXQueue &queue,const ActiveTX &completed,uint16_t sequence)
{
    // Wait for the BAR ahead of new data. Only advance past sequences
    // whose completions we own and whose retries have all retired.
    if(queue.used!=completed.members||txCount>=kQueueSize)return false;
    for(unsigned i=0;i<txCount;++i){
        const auto &tx=queuedTX(i);
        if(aggregateTID(tx)!=completed.tid)continue;
        const auto pendingSequence=Station::le16(tx.bytes+22)>>4;
        if(Ath9k::RXReorder::distance(pendingSequence,sequence)>=2048U)return false;
    }
    uint8_t bar[20]={0x84};
    memcpy(bar+4,station.config.bssid,6);
    memcpy(bar+10,board.mac,6);
    Station::put16(bar+16,uint16_t(4U|(completed.tid<<12)));
    Station::put16(bar+18,uint16_t(sequence<<4));
    prependTX(bar,sizeof(bar),true);
    return true;
}

inline bool Ath9kFamilyStation::completeAggregate(uint8_t ac,const TXQueue &queue,const AthFamilyTX &feedback,
                       bool transport,unsigned &acknowledged,uint64_t t)
{
    const auto &first=queue.slots[queue.head];
    acknowledged=0;
    const bool retryAllowed=!transport&&retryBlockAckReady(first.tid);
    // A no-ACK completion permits retry but never authenticates a BA bitmap.
    if(feedback.blockAck&&!feedback.acked)++txContradictoryBA;
    if(!feedback.blockAck&&feedback.acked)++txMissingBA;
    const bool validBA=!transport&&feedback.acked&&feedback.blockAck&&feedback.baTID==first.tid;
    if(first.tid<8){
        ++batchTID[first.tid];
        if(!validBA&&!transport)++lostTID[first.tid];
    }
    if(!transport&&feedback.acked&&!feedback.blockAck){
        if(missingBAStreak<3)++missingBAStreak;
    }else if(missingBAStreak<3)missingBAStreak=0;
    bool teardown=false,retryExhausted=false;
    uint16_t barSequence=0;
    for(unsigned remaining=first.members;remaining;--remaining){
        const auto i=remaining-1;
        const auto index=queue.index(i);
        const auto &slot=queue.slots[index];
        const unsigned bit=Ath9k::RXReorder::distance(slot.sequence,feedback.baSequence);
        if(validBA&&bit<64&&(feedback.baBitmap&(1ULL<<bit))){
            ++acknowledged;
            continue;
        }
        if(!retryAllowed){
            ++txAggregateDrops;++txRetrySessionDrops;
            teardown=true;
            continue;
        }
        if(slot.retries>=kTXAggregateRetries){
            ++txAggregateDrops;++txRetryLimitDrops;
            if(!retryExhausted||Ath9k::RXReorder::distance(slot.sequence,barSequence)<2048U)
                barSequence=(slot.sequence+1U)&4095U;
            retryExhausted=true;
            continue;
        }
        if(txCount>=kQueueSize){
            ++txAggregateDrops;++txRetryQueueDrops;
            teardown=true;
            continue;
        }
        if(!retryTXMember(ac,index,slot))return false;
    }
    if(transport)++txAggregateTransport;
    else if(!validBA)++txNoValidBA;
    else if(!acknowledged)++txEmptyBA;
    else if(acknowledged==first.members)++txCompleteBA;
    else ++txPartialBA;
    const bool radioMiss=feedback.exhausted&&!feedback.blockAck&&!feedback.acked&&!transport;
    const unsigned round=first.retries>1?2:first.retries;
    ++txBatchRounds[round];
    ++txBatchSize[first.members<=4?0:first.members<=8?1:first.members<=16?2:3];
    if(!transport&&!feedback.acked&&!feedback.blockAck)++txUnconfirmedRounds[round];
    if((validBA||radioMiss)&&retryAllowed&&!teardown){
        auto &control=blockAck.transmit(first.tid).batch;
        control.refresh(t);
        control.delivery(first.members,acknowledged);
        if(validBA&&acknowledged&&acknowledged*4<=first.members)++txSparseBA;
    }
    if((validBA||radioMiss)&&retryAllowed&&!first.retries&&!teardown){
        if(radioMiss)++txBatchRadioLosses;
        auto &ba=blockAck.transmit(first.tid);
        ba.batch.refresh(t);
        const auto before=aggregateLimit(first.tid);
        ba.batch.observe(ba.window,first.members,acknowledged,t);
        const auto after=aggregateLimit(first.tid);
        if(after<before)++txBatchReductions;
        if(after>before)++txBatchIncreases;
    }
    if(teardown||(retryExhausted&&!queueBAR(queue,first,barSequence)))endTXBlockAck(first.tid,t);
    return true;
}

inline bool Ath9kFamilyStation::updateEDCA(bool &ready)
{
    ready=true;
    if(!configured||!station.qosActive())return true;
    AthFamilyEDCA parameters[AthFamilyTxQueues]={};
    bool changed=!edcaCurrent;
    for(unsigned ac=0;ac<AthFamilyTxQueues;++ac){
        const auto &peer=station.htPeer.ac[ac];
        parameters[ac]={peer.cwMin,peer.cwMax,peer.txop,peer.aifs};
        const auto &last=edca[ac];
        changed=changed||last.cwMin!=peer.cwMin||last.cwMax!=peer.cwMax||last.txop!=peer.txop||last.aifs!=peer.aifs;
    }
    if(!changed)return true;
    if(txInFlight){ready=false;return true;}
    if(!ath_family_tx_edca(hal,parameters))return false;
    memcpy(edca,parameters,sizeof(edca));
    edcaCurrent=true;
    return true;
}

inline unsigned Ath9kFamilyStation::aggregateTID(const QueuedTX &tx)
{
    if(tx.management||tx.eapol||tx.length<32||(tx.bytes[0]&0x8cU)!=0x88U||
       (tx.bytes[1]&4U)||(tx.bytes[22]&15U)||(tx.bytes[4]&1U))return 16;
    return tx.bytes[24]&15U;
}

inline void Ath9kFamilyStation::prependTX(const uint8_t *bytes,size_t length,bool management)
{
    txHead=(txHead+kQueueSize-1)%kQueueSize;
    auto &tx=queuedTX();
    memcpy(tx.bytes,bytes,length);
    tx.length=uint16_t(length);tx.management=management;
    tx.retries=tx.powerNotice=0;tx.authorize=tx.eapol=tx.leave=tx.hardwareCCMP=false;
    tx.needsCCMP=tx.mergeable=false;
    tx.externalKind=0;tx.externalCookie=0;
    ++txCount;
}

inline void Ath9kFamilyStation::requestTXBlockAck(uint64_t t)
{
    if(tx9287NoAMPDU||txCount<3||txCount>=kPendingLimit||!blockAckReady()||backgroundBlocksData())return;
    const auto &tx=queuedTX();
    const auto tid=aggregateTID(tx);
    if(tid>=8||tx.retries)return;
    auto &agreement=blockAck.transmit(tid);
    if(agreement.active){
        if(Ath9k::BlockAck::State::inactive(t,agreement.lastActivity,agreement.timeoutTU))serviceBATimers(t);
        return;
    }
    if((pendingTXDelete&(1U<<tid))||blockAck.waiting(t,tid)||agreement.disabled||t<agreement.retryAfter)return;
    const auto header=station.header(frame,sizeof(frame),0xd0);
    const auto length=blockAck.request(frame+header,Station::le16(tx.bytes+22)>>4,t,tid,
                                     station.config.amsduEnabled);
    if(length)prependTX(frame,header+length,true);
}

inline uint16_t Ath9kFamilyStation::txWindowStart(const TXQueue &queue,unsigned tid,uint16_t sequence) const
{
    auto earliest=sequence;
    for(unsigned i=0;i<queue.used;++i){
        const auto &active=queue.slots[queue.index(i)];
        if(active.tid==tid&&Ath9k::RXReorder::distance(earliest,active.sequence)<2048)
            earliest=active.sequence;
    }
    // Missing MPDUs still occupy their sequence in the receiver's window.
    for(unsigned i=0;i<txCount;++i){
        const auto &tx=queuedTX(i);
        if(!tx.retries||aggregateTID(tx)!=tid)continue;
        const uint16_t retrySequence=Station::le16(tx.bytes+22)>>4;
        if(Ath9k::RXReorder::distance(earliest,retrySequence)<2048)earliest=retrySequence;
    }
    return earliest;
}

inline uint8_t Ath9kFamilyStation::txCategory(const QueuedTX &tx)const
{
    const bool qos=!tx.management&&!tx.eapol&&tx.length>=26&&(tx.bytes[0]&0x8cU)==0x88U;
    return qos?Ath9k::WMM::category(tx.bytes[24]):uint8_t(Ath9k::WMM::BE);
}

inline bool Ath9kFamilyStation::txWindowReady(const QueuedTX &tx,uint8_t ac,unsigned tid,uint16_t &start)const
{
    const auto &queue=txQueues[ac];
    // A BAR owns its AC until completion, including on multi-depth EDMA.
    if(queue.used&&queue.slots[queue.head].barTID<8)return false;
    if(queue.aggregates>=kTXAggregateDepth||queue.used>=queue.capacity||queue.chains>=(board.enhanced?unsigned(AthFamilyTxDepth):1U))return false;
    start=0;
    if(blockAckReady()&&tid<8&&blockAck.transmit(tid).active){
        const uint16_t sequence=Station::le16(tx.bytes+22)>>4;
        start=txWindowStart(queue,tid,sequence);
        return Ath9k::RXReorder::distance(sequence,start)<blockAck.transmit(tid).window;
    }
    return true;
}

inline bool Ath9kFamilyStation::scheduleUnblockedTX()
{
    if(txCount<2||queuedTX().management||queuedTX().eapol)return false;
    unsigned seen=0,selected=0;
    uint64_t best=UINT64_MAX;
    for(unsigned i=0;i<txCount;++i){
        const auto &candidate=queuedTX(i);
        if(candidate.management||candidate.eapol)break;
        const auto tid=aggregateTID(candidate);
        if(seen&(1U<<tid))continue;
        seen|=1U<<tid;
        uint16_t ignored=0;
        const auto ac=txCategory(candidate);
        if(!txWindowReady(candidate,ac,tid,ignored))continue;
        const auto finish=airtimeFinish[ac]+uint64_t(txQueues[ac].chains)*500U;
        if(finish<best){best=finish;selected=i;}
    }
    if(!selected)return false;
    const auto &head=queuedTX(selected);
    const auto tid=aggregateTID(head);
    unsigned run=1;
    if(tid<8&&blockAck.transmit(tid).active&&!tx9287NoAMPDU){
        const unsigned cap=blockAck.transmit(tid).batch.retryLimit(aggregateLimit(tid),head.retries);
        while(run<cap&&selected+run<txCount){
            const auto &next=queuedTX(selected+run);
            if(aggregateTID(next)!=tid||head.retries!=next.retries||
               head.needsCCMP!=next.needsCCMP||head.hardwareCCMP!=next.hardwareCCMP)break;
            ++run;
        }
    }
    // Keep all other TIDs stable, including across the ring boundary.
    // The builder applies BA, sequence, crypto, padding and airtime limits.
    uint16_t group[kTXAggregateLimit];
    for(unsigned j=0;j<run;++j)group[j]=queuedIndex(selected+j);
    for(unsigned j=selected;j>0;--j)queuedIndex(j+run-1)=queuedIndex(j-1);
    for(unsigned j=0;j<run;++j)queuedIndex(j)=group[j];
    txGrouped+=run-1;
    ++txFlowBypasses;
    return true;
}

inline unsigned Ath9kFamilyStation::aggregateLimit(unsigned tid)const
{
    const auto &ba=blockAck.transmit(tid);
    const auto limit=ba.batch.limit(ba.window);
    return limit<kTXAggregateLimit?limit:kTXAggregateLimit;
}

// Both the estimate and the hardware builder stop at the first mismatch.
// nextDistance is relative to the BA window, including sequence wrap.
inline bool Ath9kFamilyStation::eligibleSubframe(const QueuedTX &tx,const QueuedTX &first,
                        unsigned tid,uint16_t start,unsigned &nextDistance)const
{
    const auto &agreement=blockAck.transmit(tid);
    if(tx.retries!=first.retries||aggregateTID(tx)!=tid||
       (tx.needsCCMP?hardwareTXReady():tx.hardwareCCMP)!=first.hardwareCCMP||
       ((tx.bytes[24]&0x80U)&&!agreement.amsdu))return false;
    const unsigned distance=Ath9k::RXReorder::distance(Station::le16(tx.bytes+22)>>4,start);
    if(distance>=agreement.window||distance<nextDistance)return false;
    nextDistance=distance+1;
    return true;
}

// Estimate the current compatible prefix, never an earlier TID's traffic.
// Density padding and airtime depend on the selected rates. The builder
// below still validates both against the actual plan before publishing.
inline uint16_t Ath9kFamilyStation::queuedAggregateBytes(uint8_t ac,unsigned tid,uint16_t start)const
{
    if(tid>=8||txCount<2)return 0;
    const auto &q=txQueues[ac];
    const auto &agreement=blockAck.transmit(tid);
    if(!agreement.active||q.used>=q.capacity)return 0;
    unsigned slots=agreement.batch.retryLimit(aggregateLimit(tid),queuedTX().retries);
    if(slots>txCount)slots=txCount;
    if(slots>q.capacity-q.used)slots=q.capacity-q.used;
    const auto &first=queuedTX();
    unsigned total=0,nextDistance=0,count=0;
    for(;count<slots;++count){
        const auto &tx=queuedTX(count);
        if(!eligibleSubframe(tx,first,tid,start,nextDistance))break;
        const unsigned next=((total+3U)&~3U)+4U+tx.airBytes();
        if(next>station.htPeer.maximumAggregate)break;
        total=next;
    }
    return count>=2?uint16_t(total):0;
}

inline bool Ath9kFamilyStation::protectHT()const
{
    return station.htPeer.protection==1||station.htPeer.protection==3;
}

inline unsigned Ath9kFamilyStation::htExchangeOverhead(bool aggregate)const
{
    // A slow basic response gives a conservative retry budget across MCS.
    const auto response=Legacy::responseRate(station.rates,station.rateCount,0x0b);
    const bool shortPreamble=station.shortPreamble();
    const auto cts=protectHT()||station.erpProtection?
        Legacy::duration(station.txRate,14,shortPreamble):0U;
    const unsigned dynamic=station.htPeer.smps==1&&(station.htPeer.rxMCS&~255U)?
        Legacy::duration(station.txRate,20,shortPreamble)+Legacy::duration(station.txRate,14,shortPreamble):0;
    return Legacy::duration(response,aggregate?32U:14U)+(dynamic?dynamic:cts);
}

inline unsigned Ath9kFamilyStation::aggregateRateCount(const ActiveTX &tx,uint16_t bytes,unsigned txop,unsigned segmentUs) const
{
    unsigned budget=txop&&txop<4000?txop:4000;
    if(hal&&channel<=Ath9kChannels2GHz&&budget>1440){
        AthFamilyRadioStats rf={};ath_family_radio_stats(hal,&rf);
        if((rf.mciActive&&rf.btPriority)||rf.wirePriority)budget=1440;
    }
    const auto &plan=tx.descriptor;
    const auto cts=Legacy::duration(plan.ctsRate,14,station.shortPreamble());
    const auto &ac=station.htPeer.ac[plan.ac];
    Ath9k::HT20::RetrySegment segment(ac.cwMin,ac.cwMax);
    unsigned count=0;
    for(;count<tx.ht.used;++count){
        const auto rate=plan.rates[count];
        const auto bit=1U<<count;
        const bool sgi=plan.sgiSeries&bit,wide=plan.wideSeries&bit;
        const auto speed=Ath9k::HT20::kbps(rate,sgi,wide);
        const auto response=Legacy::responseRate(station.rates,station.rateCount,
            speed<12000?0x0b:speed<24000?0x0a:0x09);
        const unsigned airtime=Ath9k::HT20::budgetDuration(rate,bytes,sgi,wide,plan.stbcSeries&bit)+
            Legacy::duration(response,32)+(plan.ctsSeries&bit?cts+(plan.rts?Legacy::duration(plan.ctsRate,20,station.shortPreamble()):0U):0U);
        if(airtime>budget||!segment.add(Ath9k::HT20::budgetDuration(rate,bytes,sgi,wide,plan.stbcSeries&bit)
            +htExchangeOverhead(true))||segment.spent>segmentUs)break;
    }
    return count;
}

inline void Ath9kFamilyStation::recordTXChain(TXQueue &queue,unsigned descriptors,uint64_t t)
{
    const auto index=queue.index(queue.used);
    const auto &first=queue.slots[index];
    const auto ac=unsigned(&queue-txQueues);
    if(first.barTID>=8&&activeBAR())++barConcurrent;
    recordTXEvent(Submit,t,ac,index,first);
    if(!queue.used)probes[ac].samples=0;
    if(!queue.used)queue.progressAt=t;
    queue.used+=descriptors;
    ++queue.chains;
    txInFlight+=descriptors;
    measureIdleTXBacklog(false);
    if(txInFlight>txPeak)txPeak=txInFlight;
}

inline Ath9kFamilyStation::AggregateResult Ath9kFamilyStation::buildAggregate(uint8_t ac,unsigned tid,uint16_t windowStart,ActiveTX common,
                               unsigned skip,BuiltAggregate &out)
{
    if(!common.ht.used)return AggregateResult::None;
    if(common.ht.probe){if(!skip)++probeSkips;return AggregateResult::None;}
    auto &queue=txQueues[ac];
    const auto &first=queuedTX(skip);
    if(aggregateTID(first)!=tid||bool(first.retries)!=bool(queuedTX().retries))return AggregateResult::None;
    const auto &parameters=station.htPeer.ac[ac];
    const auto limit=station.htPeer.maximumAggregate;
    const unsigned limitMPDUs=blockAck.transmit(tid).batch.retryLimit(aggregateLimit(tid),first.retries);
    if(limitMPDUs<2||skip>queue.capacity-queue.used)return AggregateResult::None;
    auto slots=queue.capacity-queue.used-skip;
    if(slots>txCount-skip)slots=txCount-skip;
    auto &plan=common.descriptor;
    const unsigned eligible=common.ht.used;
    const unsigned minimumRates=eligible>1?2U:1U;
    uint8_t delimiters[kTXAggregateLimit]={};
    const bool protectSeries=preserveSeries&&blockAck.transmit(tid).batch.retryPressure>=3;
    unsigned fullBytes=0,candidateBytes=0,fullCount=0;
    bool capped=false;
    unsigned total=0,extra=0,rates=0,sent=0;
    // A retry MPDU already owns its encrypted payload, PN and sequence.
    // Never mix retry rounds or wrap back to an older sequence in a PPDU.
    const bool retryBatch=first.retries!=0;
    const unsigned segmentUs=txBudget(first.retries,now());
    unsigned nextDistance=0;
    bool limitedByCount=false;
    for(unsigned i=0;i<slots;++i){
        const auto &tx=queuedTX(skip+i);
        const bool offload=common.descriptor.hardwareCCMP;
        if(!eligibleSubframe(tx,queuedTX(),tid,windowStart,nextDistance))break;
        const unsigned subframe=4U+tx.airBytes();
        const unsigned next=total+extra+subframe;
        if(next>limit)break;
        const auto fitting=aggregateRateCount(common,uint16_t(next),unsigned(parameters.txop)*32U,segmentUs);
        if(fitting<minimumRates)break;
        if(sent==limitMPDUs){limitedByCount=true;break;}
        // Preserve two or more MPDUs with the whole eligible rate plan.
        // Never turn an otherwise valid pair into a single just for this.
        if(fitting==eligible){fullBytes=next;fullCount=sent+1;}
        else if(protectSeries&&fullCount>=2)capped=true;
        rates=fitting;
        total=next;
        delimiters[i]=Ath9k::HT20::delimiters(tx.airBytes(),plan.rates[0],plan.sgiSeries&1U,
            station.htPeer.density,plan.wideSeries&1U,!board.enhanced&&offload,!i&&board.firstOTP);
        extra=((4U-subframe%4U)%4U)+4U*delimiters[i];
        ++sent;
    }
    // Finish the dry run before rewinding to the last full plan. No
    // descriptor, PN or sequence has been consumed for the omitted tail.
    if(capped){
        candidateBytes=total;total=fullBytes;sent=fullCount;rates=eligible;limitedByCount=false;
    }
    if(sent<2)return AggregateResult::None;
    if(board.ar9485&&(txAggregatesInFlight>=ar9485AggregateDepth||
       (ar9485AggregateDepth==1&&txInFlight)))return AggregateResult::WaitForIdle;
    const auto base=unsigned(ac)*kTXDescriptorsPerQueue;
    common.ht.used=uint8_t(rates);
    const auto rateMask=uint8_t((1U<<rates)-1);
    plan.sgiSeries&=rateMask;
    plan.wideSeries&=rateMask;
    plan.ctsSeries&=rateMask;
    plan.stbcSeries&=rateMask;
    if(!plan.ctsSeries){plan.ctsRate=0;plan.rts=false;}
    htRates.boundRetries(common.ht,uint16_t(total),parameters.cwMin,parameters.cwMax,
        htExchangeOverhead(true),segmentUs);
    for(unsigned i=0;i<4;++i){
        const auto bit=1U<<i;
        plan.tries[i]=i<rates?common.ht.series[i].tries:0;
        plan.duration[i]=i<rates?Ath9k::HT20::duration(plan.rates[i],uint16_t(total),
            plan.sgiSeries&bit,plan.wideSeries&bit,plan.stbcSeries&bit):0;
    }
    for(unsigned i=0;i<sent;++i){
        auto &tx=queuedTX(skip+i);
        if(!protectQueuedData(tx))return AggregateResult::Error;
        const auto index=queue.index(queue.used+skip+i);
        auto &active=queue.slots[index];
        active=common;
        active.length=tx.length;active.sequence=Station::le16(tx.bytes+22)>>4;active.retries=tx.retries;
        active.members=i?1:sent;active.tid=uint8_t(tid);
        auto &member=active.descriptor;
        member.aggregate=i==0?AthFamilyAggregateFirst:i+1==sent?AthFamilyAggregateLast:AthFamilyAggregateMiddle;
        member.aggregateLength=i?0:uint16_t(total);
        member.delimiters=i+1==sent?0:delimiters[i];
        member.nextDescriptor=i+1==sent?0:txAddress[base+queue.index(queue.used+skip+i+1)];
        if(!writeTX(tx,base+index,active))return AggregateResult::Error;
    }
    out={sent,total,limitedByCount,retryBatch,rates<eligible,capped,
         fullBytes,capped?candidateBytes:total};
    return AggregateResult::Submitted;
}

inline Ath9kFamilyStation::AggregateResult Ath9kFamilyStation::publishAggregate(uint8_t ac,unsigned tid,uint16_t windowStart,const ActiveTX &common,
                                 uint64_t t)
{
    auto &queue=txQueues[ac];
    BuiltAggregate batch[kTXAggregateDepth]={};
    const auto result=buildAggregate(ac,tid,windowStart,common,0,batch[0]);
    if(result!=AggregateResult::Submitted)return result;
    const auto base=unsigned(ac)*kTXDescriptorsPerQueue;
    unsigned count=1;
    // A legacy QCU has a single TXDP. Build both A-MPDUs while idle,
    // link the first tail locally, then publish exactly once. Never
    // mutate a descriptor that the device may already be fetching.
    const unsigned skip=batch[0].sent;
    // AR9287 and reduced-depth legacy queues keep the next batch
    // in software until DONE and QCU idle agree on the previous tail.
    if(!board.enhanced&&!shared9287&&!legacySingleBatch&&txCount>=skip+2&&queue.used==0&&!batch[0].retry){
        const auto second=buildAggregate(ac,tid,windowStart,common,skip,batch[1]);
        if(second==AggregateResult::Error)return second;
        if(second==AggregateResult::Submitted){
            const auto offset=kTXDescriptor+(base+queue.index(skip-1))*kDescriptorBytes;
            if(dma->readBytes(offset,snapshot,kDescriptorBytes)!=kDescriptorBytes||
               !ath_family_link_legacy_tail(hal,snapshot,txAddress[base+queue.index(skip)])||
               dma->writeBytes(offset,snapshot,kDescriptorBytes)!=kDescriptorBytes)
                return AggregateResult::Error;
            ++count;
        }
    }
    OSSynchronizeIO();
    if(!dfs.live(now())||!ath_family_tx_start(hal,ac,txAddress[base+queue.index(queue.used)]))
        return AggregateResult::Error;
    if(count==2){queue.linkedPair=true;++legacyDoubleBatches;}
    blockAck.transmit(tid).lastActivity=t;
    for(unsigned a=0;a<count;++a){
        const auto sent=batch[a].sent,total=batch[a].total;
        for(unsigned i=0;i<sent;++i)countPublishedTX(queue.slots[queue.index(queue.used+i)],t);
        recordTXChain(queue,sent,t);
        ++queue.aggregates;
        if(++txAggregatesInFlight>txAggregatePeak)txAggregatePeak=txAggregatesInFlight;
        if(total>txLargestAggregate)txLargestAggregate=total;
        if(sent>maxAggregateMembers)maxAggregateMembers=sent;
        txHead=(txHead+sent)%kQueueSize;txCount-=sent;
        ++txAggregates;txAggregateMPDUs+=sent;
        if(batch[a].trimmed||batch[a].capped){
            if(batch[a].trimmed)++seriesTrims;
            if(batch[a].capped)++seriesCaps;
            seriesCandidateBytes+=batch[a].candidateBytes;
            seriesFullBytes+=batch[a].fullBytes;
        }
        if(batch[a].limited)++txAggregateLimitHits;
        if(batch[a].retry)txRetryAggregateMPDUs+=sent;
        txAverageAggregateBytes=txAverageAggregateBytes?(7U*txAverageAggregateBytes+total+4U)/8U:total;
    }
    return AggregateResult::Submitted;
}

inline void Ath9kFamilyStation::prepareTXAMSDU(unsigned tid)
{
    auto &first=queuedTX();
    if(tid>=8||txCount<2||!first.mergeable)return;
    const auto &ba=blockAck.transmit(tid);
    if((ba.active&&!ba.amsdu)||ba.pending)return;
    // A staged MPDU or retry already owns its sequence and IV.
    for(unsigned i=1;i<txCount;++i)
        if(aggregateTID(queuedTX(i))==tid&&!queuedTX(i).mergeable)return;

    const uint8_t *frames[Ath9k::TXAMSDU::kMaximumFrames]={first.bytes};
    uint16_t lengths[Ath9k::TXAMSDU::kMaximumFrames]={first.length};
    unsigned merged=1;
    size_t bytes=0;
    for(unsigned i=1;i<Ath9k::TXAMSDU::kMaximumFrames&&i<txCount;++i){
        const auto &tx=queuedTX(i);
        if(!tx.mergeable||aggregateTID(tx)!=tid)break;
        frames[i]=tx.bytes;lengths[i]=tx.length;
        const auto built=Ath9k::TXAMSDU::build(frames,lengths,i+1,amsduFrame,sizeof(amsduFrame));
        if(!built)break;
        merged=i+1;bytes=built;
    }
    if(merged<2)return;
    memcpy(first.bytes,amsduFrame,bytes);
    first.length=uint16_t(bytes);first.mergeable=false;

    const unsigned removed=merged-1;
    uint16_t freeSlots[Ath9k::TXAMSDU::kMaximumFrames-1];
    for(unsigned i=0;i<removed;++i)freeSlots[i]=queuedIndex(i+1);
    for(unsigned i=merged;i<txCount;++i){
        auto &tx=queuedTX(i);
        if(aggregateTID(tx)==tid){
            const auto sequence=Station::le16(tx.bytes+22)>>4;
            Station::put16(tx.bytes+22,uint16_t(((sequence+4096U-removed)&4095U)<<4));
        }
        queuedIndex(i-removed)=queuedIndex(i);
    }
    txCount-=removed;
    for(unsigned i=0;i<removed;++i)queuedIndex(txCount+i)=freeSlots[i];
    station.dataSequence[tid]=uint16_t((station.dataSequence[tid]+4096U-removed)&4095U);
    ++txAMSDUs;txAMSDUMSDUs+=merged;
}

inline bool Ath9kFamilyStation::protectQueuedData(QueuedTX &tx)
{
    if(!tx.needsCCMP)return true;
    if(!security||!security->ccmp.pairwise.installed)return false;
    const bool offload=hardwareTXReady();
    const auto start=workClockUs();
    const auto secured=offload?
        Ath9k::CCMP::hardwareFrame(security->ccmp,tx.bytes,tx.length,security->transmitFrame,sizeof(security->transmitFrame)):
        Ath9k::CCMP::encrypt(security->ccmp,tx.bytes,tx.length,security->transmitFrame,sizeof(security->transmitFrame));
    const auto elapsed=workClockUs()-start;
    if(offload){++txHardwareCCMPPrepareCalls;txHardwareCCMPPrepareUs+=elapsed;}
    else{++txSoftwareCCMPCalls;txSoftwareCCMPUs+=elapsed;}
    if(!secured||secured>sizeof(tx.bytes))return false;
    memcpy(tx.bytes,security->transmitFrame,secured);
    tx.length=uint16_t(secured);tx.hardwareCCMP=offload;
    tx.needsCCMP=tx.mergeable=false;
    return true;
}

inline bool Ath9kFamilyStation::protectQueuedManagement(QueuedTX &tx)
{
    if(!tx.management||!security||!security->pmf.negotiated||
       !Ath9k::PMF::robust(tx.bytes,tx.length)||(tx.bytes[1]&0x40U))return true;
    // Allocate the management PN in send order. Internal BA actions can
    // move ahead of other queued frames while waiting for TX to drain.
    const auto length=Ath9k::PMF::encrypt(security->ccmp,tx.bytes,tx.length,
        security->transmitFrame,sizeof(security->transmitFrame));
    if(!length)return false;
    memcpy(tx.bytes,security->transmitFrame,length);
    tx.length=uint16_t(length);
    return true;
}

inline bool Ath9kFamilyStation::submit(uint64_t t,bool refill)
{
    if(retune||csaQuiet||!dfs.live(now()))return true;
    // Complete the old generation with the rate table used to submit
    // it before allowing any refill under the new peer constraint.
    if(peerRatesChanged){
        if(txInFlight)return true;
        peerRatesChanged=false;
    }
    if(psWindow||(ps.blocksData()&&txCount&&queuedTX().powerNotice<3))return true;
    if(!txCount||!stationReady()||(!scanTX&&(!acking||!configured))||
       (board.ar9485&&txAggregatesInFlight>=ar9485AggregateDepth))return true;
    // Recheck once per tune, just before the first descriptor. Later
    // observations are enforced synchronously in receive(), even in IRQs.
    if(!scanTX&&!leaving&&!firstTXPowerChecked){
        if(!stationPowerReady())return true;
        firstTXPowerChecked=true;
    }
    if(!refill)requestTXBlockAck(t);
    bool ready=false;
    if(!updateEDCA(ready))return dmaFault("family-tx-edca");
    if(!ready)return true;

    if(txControlActive&&txCount&&activeBAR())measureBAR(true);
    while(txCount&&!txControlActive){
        scheduleUnblockedTX();
        auto &tx=queuedTX();
        const bool control=tx.management||tx.eapol;
        uint8_t barTID=16;
        if(tx.length==20&&tx.bytes[0]==0x84){
            barTID=uint8_t(Station::le16(tx.bytes+16)>>12);
            if(!retryBlockAckReady(barTID)){
                measureBAR(false);
                txHead=(txHead+1)%kQueueSize;
                --txCount;
                continue;
            }
        }
        const bool independent=barTID<8&&individualBAR&&regularTX();
        if(control&&(refill||(!independent&&txInFlight))){
            if(!refill&&barTID<8&&txInFlight)measureBAR(true);
            return true;
        }
        if(activeBAR()&&!regularTX())return true;
        const uint8_t ac=independent?uint8_t(Ath9k::WMM::category(barTID)):txCategory(tx);
        auto &queue=txQueues[ac];
        if(independent&&queue.used)return true;
        const auto limit=queue.capacity;
        const auto tid=aggregateTID(tx);
        uint16_t windowStart=0;
        measureBAR(queue.used&&queue.slots[queue.head].barTID<8);
        if(!txWindowReady(tx,ac,tid,windowStart)){
            return true;
        }
        const bool hasBA=blockAckReady()&&tid<8&&blockAck.transmit(tid).active;
        prepareTXAMSDU(tid);
        ActiveTX planned;
        if(!protectQueuedManagement(tx))return dmaFault("family-tx-pmf-prepare");
        if(!protectQueuedData(tx))return dmaFault("family-tx-ccmp-prepare");
        if(hasBA)blockAck.transmit(tid).batch.refresh(t);
        const uint16_t aggregateBytes=!tx9287NoAMPDU&&hasBA&&txCount>=2&&queue.used+1<limit?
            queuedAggregateBytes(ac,tid,windowStart):0;
        if(!planTX(tx,ac,planned,t,aggregateBytes))return dmaFault("family-tx-plan");
        planned.barTID=barTID;
        if(aggregateBytes){
            const auto aggregate=publishAggregate(ac,tid,windowStart,planned,t);
            if(aggregate==AggregateResult::Error)
                return dmaFault("family-tx-aggregate-submit");
            if(aggregate==AggregateResult::WaitForIdle)return true;
            if(aggregate==AggregateResult::Submitted){
                if(refill||(board.ar9485&&txAggregatesInFlight>=ar9485AggregateDepth))return true;
                continue;
            }
        }
        const unsigned index=queue.index(queue.used);
        auto &active=queue.slots[index];
        active=planned;
        active.tid=uint8_t(tid);
        if(!publishTX(tx,ac,ac*kTXDescriptorsPerQueue+index,active,t))
            return dmaFault("family-tx-frame-submit");
        recordTXChain(queue,1,t);
        if(hasBA)blockAck.transmit(tid).lastActivity=t;
        txControlActive=control&&!independent;
        if(txControlActive&&barTID<8&&txCount>1)measureBAR(true);
        if(independent){++barIndependent;if(txInFlight>1)++barConcurrent;}
        txHead=(txHead+1)%kQueueSize;
        --txCount;
        if(refill)return true;
    }
    return true;
}

inline bool Ath9kFamilyStation::planTX(const QueuedTX &tx,uint8_t ac,ActiveTX &active,uint64_t t,uint16_t aggregateBytes)
{
    const uint16_t air=tx.airBytes();
    const bool shortPreamble=!scanTX&&station.shortPreamble();
    const auto primary=scanTX?uint8_t(channel>Ath9kChannels2GHz?0x0b:0x1b):tx.management||tx.eapol?station.txRate:station.dataRate;
    if(Legacy::index(primary)<0)return false;
    const bool noAck=(tx.bytes[4]&1U)!=0;
    if(scanTX&&(!tx.management||tx.bytes[0]!=0x40||!noAck))return false;
    // Management, EAPOL and no-ACK frames use legacy rates. HT data uses
    // the intersection of board TX streams and the negotiated peer MCS.
    Ath9k::LegacyRateControl::Plan txHTPlan;
    const bool data=!tx.management&&!tx.eapol;
    if(station.htActive&&data&&!noAck){
        const bool two=(board.txChains&(board.txChains-1U))&&(station.htPeer.smps==3||station.htPeer.smps==1);
        const bool three=board.enhanced&&two&&(board.txChains&7U)==7U;
        const uint32_t supported=station.htPeer.rxMCS&(three?0xffffffU:two?0xffffU:0x00ffU);
        if(supported){
            const bool wide=station.txWide()&&secondary;
            const bool sgi20=board.shortGI20&&station.htPeer.shortGI;
            const bool shortGI=wide?station.htPeer.shortGI40:sgi20;
            if(!htRates.matches(supported,shortGI,wide,sgi20)&&
               !htRates.configure(supported,shortGI,wide,sgi20))return false;
            Ath9k::HTRateControl::Airtime airtime{};
            if(aggregateBytes||board.ar9485)
                airtime={aggregateBytes?aggregateBytes:air,htExchangeOverhead(aggregateBytes!=0)};
            txHTPlan=htRates.select(tx.length,t,airtime,tx.retries==0,tx.retries);
            txHTPlan.stbc=!tx9287NoSTBC&&two&&board.rxSTBC&&station.htPeer.rxSTBC&&!noAck;
            const auto &parameters=station.htPeer.ac[ac];
            htRates.boundRetries(txHTPlan,air,parameters.cwMin,parameters.cwMax,
                htExchangeOverhead(false),txBudget(tx.retries,t));
        }
    }
    AthFamilyTXPlan plan={};
    plan.noAck=noAck;plan.ac=ac;plan.hardwareCCMP=tx.hardwareCCMP;
    if(txHTPlan.used){
        plan.ldpc=board.enhanced&&board.rxLDPC&&station.htPeer.rxLDPC&&!noAck;
        for(unsigned i=0;i<txHTPlan.used;++i){
            plan.rates[i]=txHTPlan.series[i].rate;
            plan.tries[i]=txHTPlan.series[i].tries;
            if(txHTPlan.stbc&&plan.rates[i]<0x88)plan.stbcSeries|=uint8_t(1U<<i);
            plan.duration[i]=Ath9k::HT20::duration(plan.rates[i],air,txHTPlan.sgi(i),txHTPlan.wide(i),txHTPlan.stbc);
        }
        plan.wideSeries=txHTPlan.wideSeries;
        plan.sgiSeries=txHTPlan.sgiSeries;
    }else{
        plan.rates[0]=Legacy::hardwareRate(primary,shortPreamble);
        plan.tries[0]=uint8_t(noAck?1:3);
        plan.duration[0]=Legacy::duration(primary,air,shortPreamble);
        if(!noAck&&primary!=station.txRate){
            plan.rates[1]=Legacy::hardwareRate(station.txRate,shortPreamble);
            plan.tries[1]=2;plan.duration[1]=Legacy::duration(station.txRate,air,shortPreamble);
        }
    }
    plan.reduceChains=strongRuns>=16&&t>=strongAt&&t-strongAt<=1000&&strongLink(t)&&
        data&&!tx.retries&&txHTPlan.used&&!txHTPlan.probe&&!plan.stbcSeries&&!noAck;
    // HT20 in mixed format needs protection for nonmember and non-HT
    // mixed modes. ERP also protects HT and legacy OFDM rates.
    const bool htProtection=protectHT();
    if(!noAck){
        for(unsigned i=0;i<4&&plan.tries[i];++i){
            const auto rate=plan.rates[i];
            if(Ath9k::HT20::rate(rate)&&rate>=0x88&&station.htPeer.smps==1){
                plan.rts=true;plan.ctsSeries|=uint8_t(1U<<i);
            }
            if((htProtection&&Ath9k::HT20::rate(rate))||(station.erpProtection&&!Legacy::cck(rate)))
                plan.ctsSeries|=uint8_t(1U<<i);
        }
        if(plan.ctsSeries)plan.ctsRate=Legacy::hardwareRate(station.txRate,shortPreamble);
    }
    active=ActiveTX();
    active.descriptor=plan;active.ht=txHTPlan;
    active.control=tx.management||tx.eapol;active.authorize=tx.authorize;active.leave=tx.leave;
    active.length=tx.length;
    if(tx.length>=24)active.sequence=Station::le16(tx.bytes+22)>>4;
    active.retries=tx.retries;active.powerNotice=tx.powerNotice;
    active.externalKind=tx.externalKind;active.externalCookie=tx.externalCookie;
    return true;
}

inline bool Ath9kFamilyStation::writeTX(const QueuedTX &tx,unsigned slot,const ActiveTX &active)
{
    const auto &plan=active.descriptor;
    const auto primary=scanTX?uint8_t(channel>Ath9kChannels2GHz?0x0b:0x1b):active.control?station.txRate:station.dataRate;
    const auto air=tx.airBytes();
    memcpy(frame,tx.bytes,tx.length);
    const bool shortPreamble=!scanTX&&station.shortPreamble();
    uint16_t response=0;
    if(!plan.noAck){
        if(active.barTID<8)
            response=Legacy::duration(Legacy::responseRate(station.rates,station.rateCount,primary),32,shortPreamble);
        else if(active.ht.used)
            response=Ath9k::HT20::ackDuration(station.rates,station.rateCount,plan.rates[0]);
        else response=Legacy::ackDuration(station.rates,station.rateCount,primary,shortPreamble);
    }
    Station::put16(frame+2,plan.paprdMask?10:response);
    size_t length=tx.length;
    if((frame[0]&0x8cU)==0x88U&&length>=26){
        if(length+2>sizeof(frame))return false;
        memmove(frame+28,frame+26,length-26);frame[26]=frame[27]=0;length+=2;
    }
    return ath_family_tx_descriptor(hal,snapshot,txBufferAddress[slot],uint16_t(length),air,&plan)&&
       dma->writeBytes(kTXBuffer+slot*kBufferBytes,frame,length)==length&&
       dma->writeBytes(kTXDescriptor+slot*kDescriptorBytes,snapshot,sizeof(snapshot))==sizeof(snapshot);
}

inline void Ath9kFamilyStation::countPublishedTX(const ActiveTX &active,uint64_t t)
{
    if(active.barTID<8)++txBARs;
    if(!active.control){
        if(active.ht.used)++htTXFrames;else ++legacyDataTXFrames;
        if(usesTrafficPolling()&&authorizedLink)trafficPollUntil=t+kTrafficPollHoldMs;
    }
    if(active.descriptor.ctsSeries)++ctsTXFrames;
    if(active.descriptor.ldpc)++ldpcFrames;
    if(active.descriptor.stbcSeries)++stbcFrames;
    if(active.descriptor.hardwareCCMP)++hwCCMPFrames;
}

inline bool Ath9kFamilyStation::publishTX(const QueuedTX &tx,uint8_t ac,unsigned slot,const ActiveTX &active,uint64_t t)
{
    if(!writeTX(tx,slot,active))return false;
    OSSynchronizeIO();
    if(!dfs.live(now())||!ath_family_tx_start(hal,ac,txAddress[slot]))return false;
    countPublishedTX(active,t);
    if(scanTX){
        if(!scanProbe.submitted)stageAt=t+kDwellMs;
        scanProbe.submitted=true;
        ++scanProbeSubmissions;
    }
    return true;
}
