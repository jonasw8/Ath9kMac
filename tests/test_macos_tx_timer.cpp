#include "HTAdapterFixture.hpp"
static R *station(Ath9kPCIDevice &d,unsigned poll=1,bool indirect=true){
    auto *r=ready(d,true,indirect,poll);authorize(d);
    r->blockAck.tx.active=true;r->blockAck.tx.window=16;
    assert(!r->txTimerArmed&&(!poll||sourceLoops[r->txTimer]==d._iqWorkLoop));
    return r;
}
static void enqueue(Ath9kPCIDevice &d,unsigned count){
    auto *r=d._passiveRX;uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
    r->txServicing=true;
    for(unsigned i=0;i<count;++i)assert(d.networkOutput(ether,sizeof(ether)));
    r->txServicing=false;
}
static void completeHardware(R *r,bool idle=true){
    assert(r->txInFlight&&r->txBatchCount);
    if(r->txAggregate){
        auto *last=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(r->txBatchCount-1)*R::txSlotStride);
        last->status[0]=0x40000000U;last->status[1]=1;
        last->status[3]=(1U<<r->txBatchCount)-1U;
        last->status[9]=1U|(uint32_t(r->txSlots[0].sequence)<<1);
    }else{
        for(unsigned i=0;i<r->txBatchCount;++i){
            auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+i*R::txSlotStride);
            ds->status[9]=ds->status[1]=1;
        }
    }
    mmio[0x0840/4]=mmio[0x0a00/4]=idle?0:1;
}
static void fireTX(Ath9kPCIDevice &d){
    auto *r=d._passiveRX;auto *timer=r->txTimer;
    assert(timer&&r->txTimerArmed&&enabledSources[timer]&&timerDeadlines.at(timer)<=nowMs);
    assert(timerOwners.at(timer)==&d&&sourceLoops.at(timer)==d._iqWorkLoop);
    const auto action=timerActions.at(timer);timerDeadlines.erase(timer);action(&d,timer);
}
static void dispose(Ath9kPCIDevice &d){
    auto *r=d._passiveRX;auto *timer=r->txTimer;
    if(r->active){mmio[0x0840/4]=mmio[0x0a00/4]=0;d.stopPassiveRX("tx-timer-test-end");}
    assert(!r->txTimerArmed&&(!timer||!timerDeadlines.count(timer)));
    d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    if(timer)assert(!sourceLoops.count(timer)&&!timerActions.count(timer));
}
static uint64_t quietBurst(unsigned poll){
    Ath9kPCIDevice d;auto *r=station(d,poll);
    constexpr unsigned frames=200;unsigned accepted=R::txCapacity-2;enqueue(d,accepted);
    assert(d.serviceStationTX(nowMs));const auto start=nowMs;
    while(r->txCompleted<frames){
        assert(nowMs-start<10000);
        ++nowMs;
        if(r->txInFlight)completeHardware(r);
        // No incoming RX frames or IRQs. Exercise the actual existing
        // 20-ms RX timer alongside the new independent TX timer.
        if(timerDeadlines.count(d._iqTimer)&&timerDeadlines.at(d._iqTimer)<=nowMs){
            timerDeadlines.erase(d._iqTimer);d.continueIntegratedIQ();
        }
        if(r->txTimer&&timerDeadlines.count(r->txTimer)&&timerDeadlines.at(r->txTimer)<=nowMs)fireTX(d);
        const auto available=R::txCapacity-2-r->txOutstanding();
        const auto count=accepted+available>frames?frames-accepted:available;
        if(count){enqueue(d,count);accepted+=count;assert(d.serviceStationTX(nowMs));}
    }
    const auto elapsed=nowMs-start;
    assert(r->active&&r->stationLink&&r->security->authorized&&accepted==frames&&r->txACKed==frames);
    assert(!r->irqCalls&&!r->txFailed&&!r->txTimeouts&&!r->dmaResetAttempts&&!r->txTimerFailures);
    assert(r->security->ccmp.txPN==frames&&allocations==2&&mappings==2&&!frees&&!unmaps);
    uint64_t sum=0,statuses=0;for(unsigned i=0;i<4;++i){sum+=r->txMPDUCompletionsBySource[i];statuses+=r->txStatusCompletionsBySource[i];}
    assert(sum==r->txCompleted&&statuses==r->txStatusCompletions&&r->txObservedBatches==r->txBatches);
    if(poll)assert(r->txMPDUCompletionsBySource[3]&&r->txTimerCalls&&!r->txTimerArmed);
    else assert(!r->txTimer&&!r->txTimerCalls&&r->txMPDUCompletionsBySource[2]==frames);
    dispose(d);return elapsed;
}
int main(){
    const auto shared=quietBurst(0),fast=quietBurst(1);
    assert(shared>fast&&shared>=20&&fast<shared/2);
    for(bool indirect:{false,true}){
        Ath9kPCIDevice d;auto *r=station(d,1,indirect);enqueue(d,2);
        assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->txTimerArmed);
        const auto due=timerDeadlines.at(r->txTimer),arms=r->txTimerArms;
        // A burst of repeated output kicks cannot move the deadline.
        for(unsigned i=0;i<20;++i)assert(d.serviceStationTX(nowMs,false));
        assert(timerDeadlines.at(r->txTimer)==due&&r->txTimerArms==arms);
        completeHardware(r,false);
        std::vector<uint8_t> saved(deviceTXBytes(),deviceTXBytes()+2*R::txSlotStride);
        const auto writes=txDMAWrites;nowMs=due;fireTX(d);
        assert(r->txInFlight&&!r->txCompleted&&r->txTimerNoProgress==1&&txDMAWrites==writes);
        assert(!memcmp(saved.data(),deviceTXBytes(),saved.size()));
        mmio[0x0840/4]=mmio[0x0a00/4]=0;nowMs=timerDeadlines.at(r->txTimer);fireTX(d);
        assert(!r->txInFlight&&r->txCompleted==2&&r->txACKed==2&&!r->txTimerArmed);
        assert(r->txMPDUCompletionsBySource[3]==2&&r->txStatusCompletionsBySource[3]==1);
        assert(r->txObservedBatches==1&&r->txBatchObservedTotalUs==2000);
        const auto reads=txDMAReads;Ath9kPCIDevice::stationTXTimerCallback(&d,r->txTimer);
        assert(txDMAReads==reads&&r->txTimerIgnored==1&&!r->txTimerArmed);
        dispose(d);
    }
    for(unsigned stop=0;stop<3;++stop){
        Ath9kPCIDevice d;auto *r=station(d);enqueue(d,2);assert(d.serviceStationTX(nowMs));
        auto *timer=r->txTimer;const auto action=timerActions.at(timer);
        mmio[0x0840/4]=mmio[0x0a00/4]=0;
        if(stop==0)assert(d.networkEnable(false));
        else if(stop==1)Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
        else d.stopPassiveRX("test-explicit-stop");
        assert(!r->txTimerArmed&&!timerDeadlines.count(timer)&&!enabledSources[timer]);
        const auto reads=txDMAReads;action(&d,timer);assert(txDMAReads==reads&&!r->txTimerArmed);
        dispose(d);action(&d,timer); // Detached/queued callback cannot access freed resources.
    }
    for(unsigned fault=0;fault<2;++fault){
        Ath9kPCIDevice d;auto *r=station(d);enqueue(d,2);
        if(!fault){failTXTimerSchedule=true;assert(!d.serviceStationTX(nowMs));
            assert(r->txTimerFailures==1&&r->txInFlight&&!r->txTimerArmed);}
        else{assert(d.serviceStationTX(nowMs));failTXTimerSchedule=true;
            nowMs=timerDeadlines.at(r->txTimer);fireTX(d);
            assert(!r->active&&!r->txTimerArmed&&r->txTimerFailures==1);}
        failTXTimerSchedule=false;dispose(d);
    }
    for(unsigned fault=0;fault<3;++fault){
        Ath9kPCIDevice d;prepare(d);memcpy(d._macAddress,v_sta,6);
        d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
        d.setProperty("Ath9kStationBSSID","02:11:22:33:44:55");
        d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
        d.setProperty("Ath9kTXCompletionPollMs",UInt64(fault==0?21:1),32);
        failTXTimerCreation=fault==1;failTXTimerAttach=fault==2;
        assert(!d.preparePassiveRX()&&!(pciCommand&4U));
        d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes&&timerActions.empty());
    }
    for(unsigned fault=0;fault<8;++fault){
        Ath9kPCIDevice d;auto *r=station(d);assert(d.initializeControl());
        d._control->owned=true;d._control->phase=Ath9kConnected;
        auto *a=new Ath9kAdvancedState;assert(a);d._advanced=a;
        a->owner=&d;a->active=true;a->association=1;a->security=Ath9kSecuritySAE;
        r->station.config.externalMLME=r->security->external=true;
        enqueue(d,2);assert(d.serviceStationTX(nowMs)&&r->txInFlight);
        completeHardware(r);
        // Fail the service on the TX timer. The RX hang becomes visible
        // while issuing RXD, with PCU already idle as in the field report.
        if(!fault)r->station.htPeer.ac[2].aifs=0;
        else failTXReadAt=txDMAReads+1;
        stuckDMA=true;mmio[0x00fc/4]=fault==1?0x281b0:0x281c0;
        mmio[0x806c/4]=fault==2?0x102881:0x2881;
        mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
        if(fault==3)stuckBME=true;
        if(fault==4)resetClearsDMA=false;
        if(fault==5){stuckTX=true;mmio[0x0840/4]=1;}
        if(fault==6){r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;}
        const bool disconnecting=fault==7;
        if(disconnecting){
            d.beginVoluntaryDisconnect(3);
            assert(d._control->cancel&&d._control->disconnectTXPending);
        }
        const auto syncs=syncOut,writes=txDMAWrites;
        nowMs=timerDeadlines.at(r->txTimer);fireTX(d);
        assert(!r->active&&!r->stationLink&&!r->security->authorized&&!r->txTimerArmed);
        assert(!a->active);
        if(!disconnecting)assert(a->count==1&&a->events[a->head].eventType==Ath9kEventDisconnected);
        assert(syncOut==syncs&&txDMAWrites==writes&&!frees&&!unmaps);
        if(!fault){
            const auto *failure=OSDynamicCast(OSString,d.getProperty("Ath9kStationLastTXFailure"));
            assert(failure&&failure->isEqualTo("tx-edca-configure-failed"));
            assert(r->dmaResetProofVerified&&r->dmaResetAttempts==1&&r->dmaResetBurst==1);
            assert(r->runtimeRecoveryRequests==1&&!strcmp(r->runtimeRecoveryReason,"station-tx-timer-service-failed"));
            assert(!strcmp(r->dmaResetReason,"rx-dma-state-0x1c0")&&d._resetReinitPending);
            assert(!r->retainedForSafety&&!d._recoveryUncertain&&(pciCommand&6U)==2U);
            assert(!d._iqIntegratedReport.iqValid&&!r->security->ccmp.pairwise.installed);
            emulateAGC=true;
            for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
            assert(r->active&&r->dmaResetRestarts==1&&d._resetGeneration==2&&!r->stationLink);
            assert(!r->security->authorized&&mappings==2&&!frees&&!unmaps);
            d.stopControl();dispose(d);
        }else if(disconnecting){
            assert(r->dmaResetProofVerified&&r->controlDMAResetProofs==1&&!r->retainedForSafety);
            assert(!d._resetReinitPending&&!r->dmaResetRestartPending&&!d._control->disconnectTXPending);
            d.controlTick();assert(d._control->phase==Ath9kIdle&&!r->active);
            d.stopControl();dispose(d);
        }else{
            assert(!r->dmaResetProofVerified&&!d._resetReinitPending&&r->retainedForSafety);
            assert(r->dmaResetAttempts==(fault==4?1U:0U));
            d.stopControl();d.releasePassiveRX();
            assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
            // Dispose of the fixture only after modeling physical power loss.
            pciCommand=2;r->txCommand->release();r->txMemory->release();r->command->release();
            r->mapper->release();r->memory->release();delete r;
        }
        d.releaseControl();
    }
    std::printf("Actual TX timer: quiet-RX/IRQ model shared=%llu ms fast=%llu ms; completion, timer lifecycle, TX failure reporting, verified RX 0x1c0 reset and unsafe-stop quarantine passed\n",
        static_cast<unsigned long long>(shared),static_cast<unsigned long long>(fast));
}
