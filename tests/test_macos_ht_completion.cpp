#include "HTAdapterFixture.hpp"
static R *setup(Ath9kPCIDevice &d,bool indirect){
    auto *r=ready(d,true,indirect);authorize(d);
    assert(d.serviceStationTX(nowMs));finishSingle(d);
    uint8_t action[64];management(r,action);action[24]=3;action[25]=1;action[26]=r->blockAck.tx.token;
    H::put16(action+29,uint16_t(2U|(16U<<6)));assert(d.receiveHTManagement(action,33));
    return r;
}
static void batch(Ath9kPCIDevice &d){
    auto *r=d._passiveRX;uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
    r->txServicing=true;
    for(unsigned i=0;i<2;++i)assert(d.networkOutput(ether,sizeof(ether)));
    r->txServicing=false;r->htRateControl.sinceProbe=0;
    assert(d.serviceStationTX(nowMs)&&r->txAggregate&&r->txBatchCount==2);
}
static T::Descriptor *last(R *r){return reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(r->txBatchCount-1)*R::txSlotStride);}
static void complete(Ath9kPCIDevice &d,unsigned tid,bool ba){
    auto *r=d._passiveRX;auto *ds=last(r);
    ds->status[9]=1U|(uint32_t(tid)<<28);ds->status[0]=ba?0x40000000U:0;
    ds->status[1]=1;ds->status[3]=3;ds->status[4]=0;
    mmio[0x0840/4]=mmio[0x0a00/4]=0;++nowMs;
    assert(d.serviceStationTX(nowMs,false));
}
static void dispose(Ath9kPCIDevice &d){
    auto *r=d._passiveRX;
    if(r->active)d.stopPassiveRX("ht-completion-test-end");
    d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
}
static uint64_t number(const char *key){return numbers[static_cast<OSNumber *>(properties.at(key))];}
int main(){
    unsigned cases=0;
    for(bool indirect:{false,true}){
        Ath9kPCIDevice d;auto *r=setup(d,indirect);batch(d);
        const auto pn=r->security->ccmp.txPN,acked=r->txACKed;
        auto *ds=last(r);
        ds->status[9]=1U|(unsigned(r->txSlots[0].sequence)<<1);
        ds->status[0]=0x40000000U;ds->status[1]=2;ds->status[3]=3;
        mmio[0x0840/4]=mmio[0x0a00/4]=0;
        assert(d.serviceStationTX(++nowMs,false));
        assert(r->txACKed==acked&&r->txCount==2&&r->htTXRetried==2&&r->security->ccmp.txPN==pn);
        dispose(d);
    }
    for(bool indirect:{false,true})for(bool ba:{false,true})for(unsigned tid=1;tid<16;++tid){
        Ath9kPCIDevice d;auto *r=setup(d,indirect);batch(d);
        const auto pn=r->security->ccmp.txPN,acked=r->txACKed;const auto image=wire(r,0);
        const auto programs=r->txFIFO.programs;
        complete(d,tid,ba);
        assert(!r->linkTXRateKbps);
        assert(r->active&&r->stationLink&&r->security->authorized&&!r->txInFlight&&!r->retainedForSafety);
        assert(r->txACKed==acked&&r->txCount==2&&r->htTXRetried==2&&r->security->ccmp.txPN==pn);
        assert(r->htTXWrongTID==unsigned(ba)&&r->htTXFeedbackDiscarded==unsigned(ba));
        assert(r->htTXNoBATIDIgnored==unsigned(!ba)&&r->htTXNoBA==unsigned(!ba));
        assert(!r->runtimeRecoveryRequests&&!r->dmaResetAttempts&&r->txFIFO.programs==programs);
        if(ba)for(unsigned i=0;i<16;++i)assert(!r->htRateControl.stats[i].attempts&&!r->txHTTraffic[i].attempts);
        assert(r->htLastCompletion.status[9]==(1U|(uint32_t(tid)<<28)));
        assert(d.serviceStationTX(nowMs)&&r->txAggregate);
        const auto retry=wire(r,0);
        assert((retry[1]&8U)&&W::le16(image.data()+22)==W::le16(retry.data()+22));
        assert(image.size()==retry.size()&&!memcmp(image.data()+26,retry.data()+26,image.size()-26));
        const auto finalRate=r->txSlots[0].rates.series[0].rate;
        finishAggregate(d,0,3);
        assert(r->active&&r->stationLink&&r->txACKed==acked+2&&!r->txCount&&r->security->ccmp.txPN==pn);
        assert(r->linkTXRateKbps==H::kbps(finalRate,r->htRateControl.shortGI,r->htRateControl.wide));
        assert(allocations==2&&mappings==2&&!frees&&!unmaps);
        dispose(d);++cases;
    }
    {
        Ath9kPCIDevice d;auto *r=setup(d,true);batch(d);const auto pn=r->security->ccmp.txPN;
        const auto acked=r->txACKed;
        for(unsigned i=0;i<3;++i){complete(d,7,true);if(i<2)assert(d.serviceStationTX(nowMs)&&r->txAggregate);}
        assert(r->htTXWrongTID==3&&r->htTXRetried==4&&r->txBAProgressPending&&!r->txCount);
        assert(r->active&&r->stationLink&&r->txACKed==acked&&r->security->ccmp.txPN==pn);
        assert(d.serviceStationTX(nowMs)&&!r->txAggregate&&deviceTXBytes()[2048]==0x84);finishSingle(d);
        dispose(d);
    }
    for(unsigned fault=0;fault<3;++fault){
        Ath9kPCIDevice d;auto *r=setup(d,true);batch(d);
        const auto slot=r->txBatchCount-1;const auto status=1U|(3U<<21);
        auto *ds=last(r);ds->status[9]=status;ds->status[1]=1;
        mmio[0x0840/4]=mmio[0x0a00/4]=0;mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=true;
        d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);
        d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
        if(fault==1){r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;}
        if(fault==2)resetClearsDMA=false;
        if(fault==2)mmio[0x806c/4]=0x00100000; // pre-stop PCU proof also must fail safely
        const auto syncBefore=syncIn;
        assert(!d.serviceStationTX(++nowMs,false));
        assert(!r->active&&!r->stationLink&&!r->security->authorized);
        assert(r->htTXInvalidFinalSeries==1&&r->runtimeRecoveryRequests==1&&!r->htTXRetried);
        assert(number("Ath9kStationTXFailureSlot")==slot&&number("Ath9kStationTXFailureStatus9")==status);
        assert(number("Ath9kStationTXFailureRateIndex")==3&&number("Ath9kStationTXFailurePlanUsed")==1);
        assert(!reinterpret_cast<T::Descriptor *>(txTestBytes)->status[9]); // CPU head was the old incorrect snapshot
        assert(r->htLastCompletion.status[9]==status&&syncIn==syncBefore); // no whole active TX-map sync
        for(unsigned i=0;i<16;++i)assert(!r->htRateControl.stats[i].attempts);
        if(!fault){
            assert(r->dmaResetProofVerified&&d._resetReinitPending&&!r->retainedForSafety&&!d._recoveryUncertain);
            assert((pciCommand&6U)==2U&&allocations==2&&mappings==2&&!frees&&!unmaps);
            for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
            assert(r->active&&r->dmaResetRestarts==1&&d._resetGeneration==2);
            assert(!r->stationConfigured&&!r->stationLink&&!r->security->authorized&&!d._iqIntegratedReport.iqValid);
            dispose(d);
        }else{
            assert(r->retainedForSafety&&d._recoveryUncertain&&!d._resetReinitPending&&!frees&&!unmaps);
            d.releasePassiveRX();assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
            // Fixture-only independent physical power cycle permits disposal.
            stuckTX=stuckDMA=stuckBME=false;pciCommand=2;
            r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
        }
    }
    {
        Ath9kPCIDevice d;auto *r=setup(d,true);batch(d);const auto slot=r->txBatchCount-1;
        auto *ds=last(r);ds->status[9]=1U|(5U<<28);ds->status[0]=0x40000000;ds->status[1]=1;
        const auto writes=txDMAWrites;d.publishStationTXFailure("snapshot-test",slot);
        assert(properties["Ath9kStationTXFailureDescriptorValid"]==kOSBooleanTrue);
        assert(number("Ath9kStationTXFailureSlot")==slot&&number("Ath9kStationTXFailureTID")==5);
        failTXReadAt=txDMAReads+1;d.publishStationTXFailure("snapshot-read-failed",slot);failTXReadAt=0;
        assert(properties["Ath9kStationTXFailureDescriptorValid"]==kOSBooleanFalse);
        assert(!properties.count("Ath9kStationTXFailureStatus9")&&!properties.count("Ath9kStationTXFailurePlanUsed"));
        assert(txDMAWrites==writes); // Diagnostics never modify device-owned storage.
        mmio[0x0840/4]=mmio[0x0a00/4]=0;dispose(d);
        assert(strings[static_cast<OSString *>(properties["Ath9kRecoveryState"])]=="runtime-stopped-verified-reset-required");
    }
    std::printf("Actual HT completion: %u direct/indirect wrong/no-BA TID cases, same-PN retry/BAR bounds, tail snapshot, final-series verified reset, reset-budget/PCU quarantine and fresh IQ gate passed\n",cases);
}
