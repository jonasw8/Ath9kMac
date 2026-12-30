#include "MacOSRXFixture.hpp"
static void payloadCostsOneMs(UInt64 off,UInt64){if(off>=R::descriptorBytes)++nowMs;}
static R *station(Ath9kPCIDevice &d,bool bounced){
    prepare(d);bounceRX=bounced;const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
    d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());auto *r=d._passiveRX;
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;emulateNF=true;assert(d.configureStationTX());return r;
}
static void produce(R *r,unsigned i){
    fillBeacon(r,i);
    if(bounceRX){
        memcpy(deviceRXBytes()+i*R::stride,r->descriptor(i),sizeof(R::images[0]));
        memcpy(deviceRXBytes()+R::descriptorBytes+i*R::bufferStride,r->buffer(i),48);
    }
}
static void service(Ath9kPCIDevice &d,bool irq){
    mmio[E::kISR/4]=irq?1:0;d.servicePassiveRX(irq);mmio[E::kISR/4]=0;
}
int main(){
    for(bool bounced:{false,true}){
        Ath9kPCIDevice d;auto *r=station(d,bounced);const auto before=rxSyncOut;
        for(unsigned i=0;i<256;++i)produce(r,i);
        service(d,true);assert(r->consumed==32&&r->irqDescriptors==32&&r->rxBudgetPending);
        ++nowMs;service(d,false);
        assert(r->consumed==160&&r->timerContinuationDescriptors==128&&!r->timerWatchdogDescriptors&&r->rxBudgetPending);
        ++nowMs;service(d,false);
        assert(r->consumed==256&&r->timerContinuationDescriptors==224&&!r->rxBudgetPending);
        produce(r,256);nowMs+=20;service(d,false);
        assert(r->consumed==257&&r->timerWatchdogDescriptors==1&&r->watchdogDescriptors==225);
        assert(r->irqDescriptors+r->timerContinuationDescriptors+r->timerWatchdogDescriptors==r->consumed);
        assert(r->rxBudgetDeferrals==2&&!r->bankRecycles&&!r->dmaResetAttempts&&rxSyncOut==before);
        d.stopPassiveRX("budget-source-accounting-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,true);
        for(unsigned i=0;i<256;++i)produce(r,i);
        dmaReadObserver=payloadCostsOneMs;const auto start=nowMs;service(d,true);
        assert(nowMs==start+2&&r->consumed==2&&r->rxBudgetPending&&r->irqDescriptors==2);
        ++nowMs;service(d,false);
        assert(nowMs==start+5&&r->consumed==4&&r->timerContinuationDescriptors==2);
        dmaReadObserver=nullptr;
        while(r->rxBudgetPending){++nowMs;service(d,false);}
        assert(r->consumed==256&&!r->rxNoProgressRecoveries&&!r->dmaResetAttempts&&r->active);
        d.stopPassiveRX("budget-time-slice-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    std::puts("Actual RX budget: coherent/bounced DMA, IRQ 32 / continuation 128 / watchdog accounting, 2-ms cooperative slices, retained pending work and zero normal bank stops/resets passed");
}
