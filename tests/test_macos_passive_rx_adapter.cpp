#include "MacOSRXFixture.hpp"

int main() {
    Ath9kPCIDevice d;prepare(d);
    assert(d.preparePassiveRX() && syncOut==1 && !unmaps && !frees);
    R *r=d._passiveRX;
    assert(r->descriptor(R::count-1)->link==0 && r->descriptor(0)->link==r->descriptorDMA[1]);
    assert(d.startPassiveRX() && pciCommand==6 && r->active);
    for (uint32_t newer:{0x40c4U,0x40c8U,0x40ccU,0x40d4U}) {
        assert(!Ath9kPCIDevice::passiveWrite32(&d,newer,0));
        assert(mmio[newer/4]==(0xdead0000U|newer));
    }
    for (size_t i=0;i<R::count;++i) fillBeacon(r,i);
    mmio[0x4038/4]=2;mmio[0x0080/4]=1;
    Ath9kPCIDevice::passiveRXInterrupt(&d,r->interrupt,3);
    assert(r->consumed==32 && r->beacons==32 && r->bssCount==2 && r->iqStarted);
    assert(r->irqEvents==3 && r->irqCalls==1 && r->irqDescriptors==32 && !r->iqTimerPolls);
    mmio[E::kISR/4]=0; // acknowledge the simulated W1C store
    assert(d._iqIntegratedReport.asyncIQ.report.iqTriggerAttempted && (mmio[C::kTiming4/4]&C::kDoCal));
    // Hardware completes IQ only after RX is live. Supply valid 2-chain measurements.
    mmio[C::kTiming4/4]&=~C::kDoCal;
    for (unsigned chain=0;chain<2;++chain) {
        const unsigned delta=chain*C::kTiming4ChainStride;
        mmio[(C::kMeas0+delta)/4]=16384;mmio[(C::kMeas1+delta)/4]=16384;mmio[(C::kMeas2+delta)/4]=128;
    }
    for (size_t i=1;i<R::count/32;++i) {nowMs+=20;d.servicePassiveRX(false);}
    assert(!r->active && r->beacons==R::count && r->consumed==R::count && r->irqOwned==1);
    assert(r->watchdogDescriptors==R::count-32 && r->iqTimerPolls==1 && r->rateCounts[0x0b]==R::count);
    auto *rates=static_cast<OSDictionary *>(d.getProperty("Ath9kPassiveRXRateCounts"));
    assert(numbers[static_cast<const OSNumber *>(dictionaries[rates]["0x0b"])]==R::count);
    assert(r->engine.stopped && pciCommand==2 && mmio[0x981c/4]==0);
    assert(r->engine.interruptsOff && r->engine.dmaIdle && r->engine.pcuIdle && r->engine.busMasterOff);
    assert(!r->engine.failure && !r->retainedForSafety);
    for (uint32_t newer:{0x40c4U,0x40c8U,0x40ccU,0x40d4U}) assert(mmio[newer/4]==(0xdead0000U|newer));
    assert(d._iqIntegratedReport.iqCompleted && d._iqIntegratedReport.iqChainsCorrected==2);
    assert(d._iqIntegratedReport.preparationPassed && syncOut==1 && syncIn==R::count/32);
    assert(!unmaps&&!frees);d.releasePassiveRX();assert(unmaps==1&&frees==1);
    // Hundreds of unclaimed callbacks must neither drain DMA nor poll IQ
    // nor rearm MSI. After a bounded streak, leave RX active with IRQs
    // masked and let the watchdog inspect the MAC directly.
    Ath9kPCIDevice storm;prepare(storm);preferMSI=automaticMSIBME=true;
    assert(storm.preparePassiveRX()&&storm.startPassiveRX());
    auto *sr=storm._passiveRX;fillBeacon(sr,0);
    storm.servicePassiveRX(false);
    assert(sr->beacons==1 && sr->iqStarted && sr->iqTimerPolls==1 && !sr->irqOwned);
    fillBeacon(sr,1);const unsigned beforeSpurious=syncIn;
    const auto beforeIQ=storm._iqIntegratedReport.asyncIQ.report.iqPolls;
    mmio[E::kISR/4]=0;mmio[E::kMSI/4]&=~1U;
    for (unsigned i=0;i<1000;++i) Ath9kPCIDevice::passiveRXInterrupt(&storm,sr->interrupt,1);
    assert(sr->active && sr->pollingFallback && sr->irqUnclaimedStreak==R::unclaimedIRQBudget);
    assert(sr->irqSpurious==1000 && sr->irqOwned==0 && sr->irqDescriptors==0);
    assert(sr->consumed==1 && syncIn==beforeSpurious && syncOut==1);
    assert(storm._iqIntegratedReport.asyncIQ.report.iqPolls==beforeIQ && sr->iqTimerPolls==1);
    assert(!enabledSources[sr->interrupt] && !mmio[E::kIER/4] && !(mmio[E::kMSI/4]&1U));
    assert((pciCommand&6U)==6U && sr->engine.running && mmio[0x981c/4]==1);
    mmio[E::kISR/4]=1;nowMs+=20;storm.servicePassiveRX(false);
    assert(sr->beacons==2 && sr->watchdogDescriptors==2 && sr->engine.lastAsyncCause==0);
    assert(sr->engine.lastISR==1 && !sr->irqOwned && sr->iqTimerPolls==2 && !mmio[E::kIER/4]);
    mmio[E::kISR/4]=0;
    // A full 30-second IQ window remains pending until its real deadline;
    // accumulator snapshots are raw evidence, never proof of completion.
    mmio[C::kMeas0/4]=123;mmio[(C::kMeas1+C::kTiming4ChainStride)/4]=456;
    for (unsigned i=1;i<1500 && sr->active;++i) {nowMs+=20;storm.servicePassiveRX(false);}
    assert(!sr->active && sr->engine.stopped && sr->consumed==2 && !sr->retainedForSafety);
    const auto &timeout=storm._iqIntegratedReport.asyncIQ.report;
    assert(timeout.result==C::Result::IQTimeout && timeout.iqElapsedMs==30000);
    assert(!timeout.iqCompleted && !timeout.correctedChains && timeout.iqPolls<=1501);
    assert(sr->iqTimerPolls==1501 && sr->irqCalls==1000 && sr->irqEvents==1000);
    assert(timeout.snapshot.values[C::SnapshotPowerI0]==123 && timeout.snapshot.values[C::SnapshotPowerQ1]==456);
    assert(timeout.snapshot.validMask&(1U<<C::SnapshotPowerQ1));
    storm.releasePassiveRX();assert(unmaps==1&&frees==1);
    // Descriptor error categories may overlap (CRC+PHY), while the total
    // counts each rejected descriptor once. No invalid frame starts IQ.
    Ath9kPCIDevice errors;prepare(errors);assert(errors.preparePassiveRX()&&errors.startPassiveRX());
    auto *er=errors._passiveRX;
    for (unsigned i=0;i<6;++i) fillBeacon(er,i);
    er->descriptor(0)->hw[8]=S::kDone|S::kCRCError|S::kPHYError;
    er->descriptor(1)->hw[8]=S::kDone|S::kDecryptCRCError|S::kMICError;
    er->descriptor(2)->hw[8]=S::kDone;
    er->descriptor(3)->hw[1]=0;
    er->descriptor(4)->hw[0]=0x90000000;
    er->descriptor(5)->hw[0]=0x1b000000;
    errors.servicePassiveRX(false);
    assert(er->errors==5 && er->crcErrors==1 && er->phyErrors==1 && er->decryptErrors==1 && er->micErrors==1);
    assert(er->frameNotOK==1 && er->lengthErrors==1 && er->corruptDescriptors==1 && !er->otherErrors);
    assert(er->validFrames==1 && er->rateCounts[0x1b]==1 && er->rateCounts[0x90]==0);
    errors.stopPassiveRX("error-classification-complete");errors.releasePassiveRX();
    Ath9kPCIDevice empty;prepare(empty);assert(empty.preparePassiveRX()&&empty.startPassiveRX());
    nowMs+=32000;empty.servicePassiveRX(false);
    assert(!empty._passiveRX->active && !empty._passiveRX->iqStarted && !empty._passiveRX->beacons);
    assert(!empty._iqIntegratedReport.iqCompleted && empty._passiveRX->engine.stopped);
    empty.releasePassiveRX();assert(unmaps==1&&frees==1);
    Ath9kPCIDevice invalid;prepare(invalid);badSegment=true;
    assert(!invalid.preparePassiveRX() && pciCommand==2);invalid.releasePassiveRX();assert(frees==1&&unmaps==1);
    Ath9kPCIDevice sleeping;prepare(sleeping);assert(sleeping.preparePassiveRX()&&sleeping.startPassiveRX());
    IOPowerStateChangeNotification note{};note.returnValue=999;
    assert(Ath9kPCIDevice::passivePowerNotice(&sleeping,nullptr,kIOMessageSystemWillSleep,nullptr,&note,0)==0);
    assert(note.returnValue==0 && sleeping._passivePowerBlocked && !sleeping._passiveRX->active && pciCommand==2);
    assert(!sleeping.startPassiveRX());sleeping.releasePassiveRX();
    Ath9kPCIDevice stuck;prepare(stuck);assert(stuck.preparePassiveRX()&&stuck.startPassiveRX());
    R *retained=stuck._passiveRX;stuckBME=true;stuck.stopPassiveRX("test-stop-failure");
    assert(retained->retainedForSafety && !retained->engine.stopped && stuck._iqIntegratedReport.cleanupFailed);
    stuck.releasePassiveRX();assert(!unmaps&&!frees && dmaBytes); // never unmap live device addresses
    // End the simulated device's lifetime, then release the intentionally retained fixture.
    stuckBME=false;pciCommand=2;retained->command->release();retained->mapper->release();retained->memory->release();delete retained;
    // Regression: Apple MSI registration sets BME and INTx-disable (0x404),
    // including while its vector is disabled. Both real adapters run here.
    const Ath9k::SiliconRevision silicon{0,0x180,2,true,true};
    for (bool initiallyAwake:{false,true}) {
        Ath9kPCIDevice init;prepare(init);
        init._initialRTCAwake=initiallyAwake;
        init._powerOnTouched=!initiallyAwake;
        init._integratedRunning=init._integratedAsyncPending=false;
        mmio[0x981c/4]=0;
        mmio[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
        preferMSI=automaticMSIBME=true;
        assert(init.preparePassiveRX());
        auto *ir=init._passiveRX;
        assert(ir->msi && ir->pciBeforeIRQ==2 && ir->pciAfterIRQ==0x406);
        assert(ir->pciAfterQuiesce==0x402 && ir->pciQuiescedForINI && pciCommand==0x402);
        assert(init.getProperty("Ath9kDMABusMasterEnabled")==kOSBooleanFalse);
        init.runIntegratedINI(silicon);
        auto *mask=static_cast<OSNumber *>(init.getProperty("Ath9kIntegratedINIPrerequisiteMask"));
        auto *rows=static_cast<OSNumber *>(init.getProperty("Ath9kIntegratedINIRows"));
        assert(mask && mask->unsigned32BitValue()==0);
        assert(rows && rows->unsigned32BitValue()==714 && init._integratedAttempted);
        assert(!init._integratedRunning && (pciCommand&6)==2);
        init.releasePassiveRX();assert(unmaps==1 && frees==1);
    }
    // MSI can still deliver the first frame after BME is deliberately enabled
    // again by the RX engine, with only its prepared mapping exposed.
    Ath9kPCIDevice msirx;prepare(msirx);preferMSI=automaticMSIBME=true;
    assert(msirx.preparePassiveRX() && pciCommand==0x402);
    assert(msirx.startPassiveRX() && pciCommand==0x406);
    fillBeacon(msirx._passiveRX,0);mmio[0x4038/4]=2;mmio[0x0080/4]=1;
    msirx.servicePassiveRX(true);
    assert(msirx._passiveRX->beacons==1 && msirx._passiveRX->irqOwned==1);
    msirx.stopPassiveRX("msi-test-complete");assert((pciCommand&6)==2);
    assert(msirx._passiveRX->engine.stopped && !msirx._passiveRX->retainedForSafety);
    assert(!msirx._passiveRX->engine.failure);
    for (uint32_t newer:{0x40c4U,0x40c8U,0x40ccU,0x40d4U}) {
        assert(!Ath9kPCIDevice::passiveWrite32(&msirx,newer,0));
        assert(mmio[newer/4]==(0xdead0000U|newer));
    }
    msirx.releasePassiveRX();
    // Even failed factory/addEventSource calls may already have registered
    // MSI. Their BME side effect must be undone before reporting failure.
    for (bool factoryFailure:{false,true}) {
        Ath9kPCIDevice broken;prepare(broken);preferMSI=automaticMSIBME=true;
        failIRQCreation=factoryFailure;failIRQAttach=!factoryFailure;
        assert(!broken.preparePassiveRX() && pciCommand==0x402);
        assert(broken._passiveRX->pciQuiescedForINI && !broken.passiveRXPrepared());
        broken.releasePassiveRX();assert(unmaps==1 && frees==1);
    }
    Ath9kPCIDevice msiStuck;prepare(msiStuck);preferMSI=automaticMSIBME=stuckBME=true;
    assert(!msiStuck.preparePassiveRX() && (pciCommand&4));
    auto *held=msiStuck._passiveRX;
    assert(held->retainedForSafety && !held->pciQuiescedForINI && msiStuck._recoveryUncertain);
    assert(msiStuck.getProperty("Ath9kDMABusMasterEnabled")==kOSBooleanTrue);
    msiStuck.releasePassiveRX();assert(!unmaps && !frees && dmaBytes);
    stuckBME=false;pciCommand=2;held->command->release();held->mapper->release();held->memory->release();delete held;
    // A BME bit set by any later caller is still refused by the actual INI
    // gate and reported from physical PCI config, rather than a stale flag.
    Ath9kPCIDevice blocked;prepare(blocked);assert(blocked.preparePassiveRX());
    blocked._integratedRunning=blocked._integratedAsyncPending=false;
    pciCommand|=4;
    blocked.runIntegratedINI(silicon);
    assert(!blocked._integratedAttempted);
    assert(static_cast<OSNumber *>(blocked.getProperty("Ath9kIntegratedINIPrerequisiteMask"))->unsigned32BitValue()==0x200);
    assert(static_cast<OSString *>(blocked.getProperty("Ath9kIntegratedINIPrerequisiteBlocker"))->isEqualTo("pci-bus-master-enabled"));
    assert(blocked.getProperty("Ath9kDMABusMasterEnabled")==kOSBooleanTrue);
    blocked.releasePassiveRX();assert(!(pciCommand&4) && unmaps==1 && frees==1);
    std::puts("Actual macOS RX adapter model: IRQ order/storm fallback, paced IQ, 1024 beacons, error/rate diagnostics, MSI BME and safe teardown passed");
}
