#include "Ath9kRuntime.hpp"
#include "../Hardware/Families/AR9002/AR9287RFSetup.hpp"
#include "../Hardware/Families/AR9002/AR9287Regulatory.hpp"
bool Ath9kPCIDevice::startBackgroundScan(bool active,const uint8_t *ssid,size_t length,uint16_t channels){
    auto *a=_advanced;auto *r=_passiveRX;auto *c=_control;
    if(length>32||(length&&!ssid)||!a||a->background||!r||!c||!r->stationLink||!r->active||!r->stationConfigured||
       c->scan||c->pending||c->waiting||c->cancel||c->csaPending||
       r->rfKillBlocked||r->retainedForSafety||r->nfWaiting||r->periodicNF.pending||
       _iqIntegratedReport.asyncIQ.pending||!_iqIntegratedReport.iqValid||r->adcDC.pending||
       (r->security&&(!r->security->authorized||r->security->pairRekey))||!wakeStationRadio())return false;
    auto *b=new Ath9kBackgroundState;if(!b)return false;
    b->station=r->station;b->reorder=r->reorder;b->blockAck=r->blockAck;b->legacy=r->rateControl;b->ht=r->htRateControl;
    b->power=r->powerSave;b->adc=r->adcDC;b->home=r->station.config.channel;
    b->activeRequested=b->probe.requested=active;b->probe.length=uint8_t(length);
    if(length)memcpy(b->probe.ssid,ssid,length);
    b->remaining=(channels?channels:0x1fffU)&c->rxMask&uint16_t(~(1U<<(b->home-1)));b->iqTime=_iqIntegratedReport.asyncIQ.report.iqLastCompleteMs;
    for(unsigned i=0;i<2;++i){if(!(_boardCalibration.rxMask&(1U<<i)))continue;if(!passiveRead32(this,C::kTiming4+i*C::kTiming4ChainStride,&b->iq[i])||
       (_iqIntegratedReport.asyncIQ.ht40&&!passiveRead32(this,0x99b4+i*0x1000,&b->dc[i]))){delete b;return false;}}
    const auto now=integratedNowMs(this);
    if(!(b->iq[0]&C::kIQEnable)||(b->iq[0]&C::kDoCal)||now<b->iqTime||
       now-b->iqTime>R::iqValidityIntervalMs-45000){delete b;return false;}
    b->phase=Ath9kBackgroundState::Enter;b->deadline=now+2000;b->totalDeadline=now+45000;
    c->coverage.begin(now,true,false);
    c->coverage.visited=Ath9kScanCoverage::bit(b->home);
    a->background=b;r->powerSave.enabled=false;r->nextKeepaliveMs=now+60000;
    if(!armControlTimer(1)){
        // A scheduling error can already have unwound the visit through controlFailure.
        if(a->background==b){c->coverage.running=false;r->powerSave=b->power;a->background=nullptr;delete b;}
        return false;
    }
    setProperty("Ath9kBackgroundScan","entering-power-save");return true;
}
void Ath9kPCIDevice::backgroundTXComplete(bool enter,bool ack){
    auto *b=_advanced?_advanced->background:nullptr;if(!b)return;
    if((enter&&b->phase==Ath9kBackgroundState::Enter)||(!enter&&b->phase==Ath9kBackgroundState::Exit)){
        b->waiting=false;b->acked=ack;
    }
}
void Ath9kPCIDevice::abortBackgroundScan(Ath9kScanResult result,const char *reason){
    auto *a=_advanced;if(!a||!a->background)return;auto *b=a->background;a->background=nullptr;
    if(_control&&b->phase!=Ath9kBackgroundState::ChannelSwitch)finishControlScan(result,reason);
    // Erase a detached security epoch on cancel, forget, power transition or
    // unrecoverable failure. The DMA mappings keep their existing quarantine.
    delete b;
    if(_passiveRX){_passiveRX->powerSave.reset();_passiveRX->station.disable();_passiveRX->txCount=0;}
    // After a proven reset the DMA lease has already ended. A failed INI
    // timer can abort here before stopPassiveRX would republish link-down.
    if(_passiveRX&&!_passiveRX->lease&&!_passiveRX->active&&_passiveRX->stationLink)stationLinkUpdate();
    setProperty("Ath9kBackgroundScan","aborted");
}
bool Ath9kPCIDevice::serviceBackgroundScan(uint64_t now){
    auto *a=_advanced;auto *b=a?a->background:nullptr;auto *r=_passiveRX;auto *c=_control;if(!b||!r||!c)return false;
    using B=Ath9kBackgroundState;
    if(now>=b->totalDeadline||r->retainedForSafety||_recoveryUncertain){
        if(now>=b->totalDeadline&&b->phase!=B::ChannelSwitch)
            abortBackgroundScan(Ath9kScanTimedOut,"background-scan-deadline");
        else if(b->phase==B::ChannelSwitch){controlFailure("channel-switch-transaction-failed");return true;}
        controlFailure("background-scan-transaction-failed");
        return true;
    }
    if(b->phase==B::ChannelSwitch){
        if(!a->active){controlFailure("channel-switch-session-lost");return true;}
        if(!r->active||!r->stationConfigured||!_iqIntegratedReport.iqValid||!b->targetBeacon)return true;
        if(r->security)delete r->security;
        r->security=b->security;
        b->security=nullptr;
        r->station=b->station;r->station.lastBeacon=now;
        r->blockAck=b->blockAck;r->reorder=b->reorder;r->rateControl=b->legacy;
        r->htRuntimeConfigured=false;
        r->powerSave.reset(r->station.config.powerSave);
        r->nextKeepaliveMs=now+30000;
        if(r->station.config.hardwareRXCCMP&&(!beginHardwareKeyUpdate()||!finishHardwareKeyUpdate())){
            controlFailure("channel-switch-key-restore-failed");return true;
        }
        const bool moved=b->home!=c->channel;
        a->background=nullptr;delete b;
        c->phase=Ath9kConnected;c->waiting=false;if(moved)++c->csaCount;
        setProperty("Ath9kChannelSwitchStatus","complete");
        if(moved)advancedEvent(Ath9kEventChannelChanged,nullptr,0,0,r->station.htActive?1:0);
        stationLinkUpdate();
        if(_networkSink.writable)_networkSink.writable(_networkSink.context);
        return true;
    }
    if(b->phase==B::Enter||b->phase==B::Exit){
        if(b->acked&&!r->txOutstanding()){
            if(b->phase==B::Enter){b->phase=B::Leaving;b->station.sequence=r->station.sequence;}
            else{b->phase=B::Home;b->deadline=now+150;r->powerSave=b->power;r->nextKeepaliveMs=now+30000;}
        }else{
            if(now>=b->deadline){controlFailure("background-power-null-not-acked");return true;}
            if(!b->waiting&&!r->txOutstanding()){
                if(b->attempts>=3&&b->phase==B::Enter){
                    // The AP may have received PM=1 despite losing the ACK.
                    // Stay on-channel and require a PM=0 ACK before resuming.
                    b->phase=B::Exit;b->cancel=true;b->remaining=0;b->attempts=0;b->deadline=now+2000;
                    setProperty("Ath9kBackgroundScan","enter-unconfirmed-returning");
                    return true;
                }
                if(b->attempts>=3){controlFailure("background-power-null-retry-limit");return true;}
                const bool enter=b->phase==B::Enter;
                const auto n=r->station.header(r->managementScratch,sizeof(r->managementScratch),enter?0x1148:0x0148);
                if(!n||!enqueueStationControl(r->managementScratch,n)){controlFailure("background-null-queue-failed");return true;}
                r->txPowerNull[r->txHead]=enter?Ath9k::PowerSave::Null::ScanEnter:Ath9k::PowerSave::Null::ScanExit;
                b->waiting=true;++b->attempts;(void)armStationTXTimer();
            }
            return true;
        }
    }
    if(b->phase==B::Home){
        if(now<b->deadline)return true;
        // One extra short visit for channels with fewer than two accepted
        // announcements. Always return home and ACK PM=0 between visits.
        // Never add full resets, a third pass or a new overall deadline.
        if(!b->remaining&&b->repeatSparse&&!b->secondPass&&!b->cancel&&!b->fullRetuneOnly){
            b->remaining=c->coverage.visited&c->rxMask&
                uint16_t(~(c->coverage.twice|Ath9kScanCoverage::bit(b->home)));
            b->secondPass=true;
        }
        if(b->secondPass&&(!b->repeatSparse||b->fullRetuneOnly||b->cancel||now+12000>=b->totalDeadline))
            b->remaining=0;
        if(!b->remaining){
            const auto result=b->cancel?Ath9kScanCancelled:b->passiveFallback?Ath9kScanPassiveFallback:Ath9kScanComplete;
            finishControlScan(result,b->cancel?"background-cancelled":
                b->passiveFallback?"background-probe-readiness-deadline":"background-complete");
            a->background=nullptr;delete b;
            setProperty("Ath9kBackgroundScan","complete");publishAdvancedScanCompletion();stationLinkUpdate();
            if(_networkSink.writable)_networkSink.writable(_networkSink.context);
            return true;}
        b->phase=B::Enter;b->acked=b->waiting=false;b->attempts=0;b->deadline=now+2000;r->powerSave.enabled=false;return true;
    }
    if(b->phase==B::Leaving){
        if(r->txOutstanding())return true;
        if(!b->remaining){b->phase=B::Exit;b->deadline=now+2000;b->attempts=0;b->acked=b->waiting=false;return true;}
        b->station=r->station;b->reorder=r->reorder;b->blockAck=r->blockAck;b->legacy=r->rateControl;b->ht=r->htRateControl;
        b->security=r->security;r->security=nullptr;b->detached=true;
        unsigned ch=1;while(ch<=13&&!(b->remaining&(1U<<(ch-1))))++ch;
        if(ch>13){controlFailure("background-channel-mask-empty");return true;}
        b->remaining&=uint16_t(~(1U<<(ch-1)));
        b->phase=B::Away;b->probe.channel();
        const int fast=fastBackgroundChannel(uint8_t(ch));
        if(fast<0){controlFailure("background-fast-away-failed");return true;}
        b->fast=fast>0;
        if(!b->fast)b->repeatSparse=false;
        if(!fast&&!controlRetune(uint8_t(ch),false)){controlFailure("background-away-retune-failed");return true;}
        // One channel per visit. No temporary association or probe with
        // an uncalibrated TX path, and no credentials assigned to a scan.
        b->phase=B::Away;
        b->deadline=b->fast?integratedNowMs(this)+120:now+(b->activeRequested?1500:700);
        ++b->visits;c->waiting=false;
        setProperty("Ath9kBackgroundScan","off-channel");return true;
    }
    if(b->phase==B::Away){
        if(!r->active){if(now>=b->deadline){controlFailure("background-away-preparation-timeout");}return true;}
        const auto channelBit=Ath9kScanCoverage::bit(c->channel);
        c->coverage.visited|=channelBit;
        if(b->secondPass)c->coverage.revisited|=channelBit;
        if(!b->cancel&&b->activeRequested&&r->scanTX&&r->stationConfigured&&_iqIntegratedReport.iqValid&&
           !r->nfWaiting&&!r->periodicNF.pending&&_networkEnabled&&now+150<b->deadline){
            const auto n=b->probe.probe(r->managementScratch,sizeof(r->managementScratch),_macAddress,c->channel,now,
                !r->txBlocked&&!r->rfKillBlocked&&!_iqIntegratedReport.asyncIQ.pending);
            if(n&&!enqueueStationControl(r->managementScratch,n)){controlFailure("background-probe-queue-failed");return true;}
        }
        if(now+(b->fast?0:150)<b->deadline)return true;
        if(!b->cancel&&b->activeRequested&&r->scanTX&&!b->probe.submitted){
            b->passiveFallback=true;
            c->coverage.expired|=channelBit;
        }
        const int fast=b->fast?fastBackgroundChannel(b->home):0;
        if(fast<0){controlFailure("background-fast-home-failed");return true;}
        if(!fast)b->repeatSparse=false;
        if(!fast&&!controlRetune(b->home,true)){controlFailure("background-home-retune-failed");return true;}
        b->phase=B::Returning;b->deadline=now+3000;c->waiting=false;return true;
    }
    if(b->phase==B::Returning){
        if(!r->active){if(now>=b->deadline)controlFailure("background-home-preparation-timeout");return true;}
        if(now<b->iqTime||now-b->iqTime>R::iqValidityIntervalMs){controlFailure("background-home-iq-expired");return true;}
        // Reapply verified coefficients only to their original channel/width.
        // Reset generation changes, but keys, PN, replay and BA windows do not.
        const C::Bus cal{this,passiveRead32,passiveCalWrite32,powerDelay,integratedNowMs};
        for(unsigned i=0;i<2;++i){if(!(_boardCalibration.rxMask&(1U<<i)))continue;const uint32_t mask=C::kICoffMask|C::kQCoffMask|(i?0:C::kIQEnable);
            if(!C::update(cal,C::kTiming4+i*C::kTiming4ChainStride,mask,b->iq[i]&mask,_iqIntegratedReport.asyncIQ.report)){
                controlFailure("background-home-iq-restore-failed");return true;}}
        if(b->station.config.secondary){
            // ADC-DC writer is scoped to the calibration transaction.
            r->adcDC.pending=true;
            bool ok=passiveCalWrite32(this,0x99b4,b->dc[0])&&(!(_boardCalibration.rxMask&2U)||passiveCalWrite32(this,0xa9b4,b->dc[1]));r->adcDC.pending=false;
            if(!ok){controlFailure("background-home-adc-restore-failed");return true;}r->adcDC=b->adc;
        }
        if(r->security)delete r->security;
        r->security=b->security;b->security=nullptr;b->detached=false;
        r->station=b->station;r->reorder=b->reorder;r->blockAck=b->blockAck;r->rateControl=b->legacy;r->htRateControl=b->ht;
        r->station.lastBeacon=now;r->stationRequested=true;r->scanTX=false;r->stationConfigured=false;
        auto &report=_iqIntegratedReport.asyncIQ.report;report.iqValid=report.iqCompleted=true;report.iqDeferredUntilRX=false;report.iqLastCompleteMs=b->iqTime;
        I::calibrationReport(_iqIntegratedReport);r->iqStarted=true;r->nextIQMs=b->iqTime+R::iqValidityIntervalMs;
        if(!configureStationTX()){controlFailure("background-home-tx-restore-failed");return true;}
        if(r->station.config.hardwareRXCCMP&&(!beginHardwareKeyUpdate()||!finishHardwareKeyUpdate())){controlFailure("background-hardware-key-restore-failed");return true;}
        b->phase=B::Exit;b->deadline=now+2000;b->attempts=0;b->waiting=b->acked=false;c->phase=Ath9kConnected;
        setProperty("Ath9kBackgroundScan","returning-to-home");return true;
    }
    return true;
}

bool Ath9kPCIDevice::startExternalChannelSwitch(uint8_t channel){
    auto *a=_advanced;auto *c=_control;auto *r=_passiveRX;
    if(!a||!a->active||a->background||!c||!c->profileValid||!r||
       c->cancel||!r->lease||!r->active||!r->stationLink||!r->stationConfigured||
       r->station.phase!=W::Phase::Associated||!r->station.config.externalMLME||
       r->rfKillBlocked||r->retainedForSafety||!_iqIntegratedReport.iqValid||
       (r->security&&(!r->security->authorized||r->security->pairRekey)))return false;
    Ath9k::Regulatory::Decision decision;
    if(Ath9k::AR9287Regulatory::prepare(_boardCalibration,c->country,channel,c->profile.powerLimitTwiceDb,
        decision,c->channelPlan)!=Ath9k::Regulatory::Result::Ready)return false;
    auto *transition=new Ath9kBackgroundState;
    if(!transition)return false;
    transition->home=c->channel;
    transition->phase=Ath9kBackgroundState::ChannelSwitch;
    transition->totalDeadline=integratedNowMs(this)+15000;
    transition->station=r->station;
    transition->station.config.channel=channel;
    transition->station.config.secondary=0;
    transition->station.ht40Active=false;
    transition->station.htPeer.operationWide=false;
    transition->station.htPeer.secondary=0;
    transition->legacy=r->rateControl;
    transition->blockAck=r->blockAck;
    transition->reorder=r->reorder;
    transition->reorder.dropPending();
    transition->security=r->security;r->security=nullptr;
    transition->detached=true;a->background=transition;
    c->profile.flags&=~uint32_t(Ath9kHT40Plus|Ath9kHT40Minus);
    c->profile.channel=channel;
    // Preserve the association and keys while the radio independently
    // proves DMA idle and obtains fresh calibration on the new channel.
    r->txCount=0;
    setProperty("Ath9kChannelSwitchStatus","preparing");
    if(!controlRetune(channel,true)){controlFailure("channel-switch-retune-failed");return false;}
    return armControlTimer(1);
}

int Ath9kPCIDevice::fastBackgroundChannel(uint8_t channel){
    auto *a=_advanced;auto *b=a?a->background:nullptr;auto *r=_passiveRX;auto *c=_control;
    if(!b||!r||!c||b->activeRequested||b->fullRetuneOnly||b->station.config.secondary||channel<1||channel>13||
       !(c->rxMask&(1U<<(channel-1)))||!r->active||!r->lease||r->retainedForSafety||_recoveryUncertain||
       _iqIntegratedReport.spurSelected||r->nfWaiting||r->periodicNF.pending||_iqIntegratedReport.asyncIQ.pending||r->adcDC.pending)return 0;
    Ath9k::AR9287RFSetup::Plan rf;
    if(!Ath9k::AR9287RFSetup::prepare(_boardCalibration,uint16_t(2407+5*channel),rf)||rf.spurSelected)return 0;
    // The optimized path deliberately excludes spur-table and width changes;
    // those use the complete reset/INI/calibration path. No reset generation
    // is fabricated, and away reception never grants transmission.
    auto fail=[&](){E::fail(r->engine,0x997c,"fast-channel-transaction-failed");return -1;};
    if(r->interrupt)r->interrupt->disable();
    const E::Bus bus{this,passiveRead32,passiveWrite32,passiveBusMaster,powerDelay};
    const bool tx=stopStationTX(false),rx=E::stop(bus,r->engine);
    // Preserve the first stop report. Before touching the RF bus a known RX
    // stop can use the same verified reset as a planned control retune.
    if(tx&&!rx&&r->txStopVerified&&r->engine.resetRequired&&c->owned&&
       b->phase==Ath9kBackgroundState::Away&&b->detached&&
       !_iqIntegratedReport.failureValid&&!_iqIntegratedReport.cleanupFailed){
        // A handled reset can also mean quarantine and deletion of the visit.
        if(!recoverRXDMA(false,PassiveStopMode::ControlRetune)||a->background!=b||
           !r->dmaResetProofVerified||!r->dmaResetRestartPending||!_resetReinitPending||
           !r->engine.stopped||r->active||r->lease||r->retainedForSafety||
           _recoveryUncertain||!_operationalRecoverable)return -1;
        b->fullRetuneOnly=true;
        setProperty("Ath9kBackgroundDMAFallbacks",++r->backgroundDMAFallbacks,64);
        setProperty("Ath9kBackgroundLastDMAFallback",channel==b->home?"home":"away");
        setProperty("Ath9kBackgroundDMAFallbackChannel",channel,8);
        return 0; // controlRetune consumes the proven reset on the next INI tick.
    }
    if(!tx||!rx||r->engine.failure||(_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U)return fail();
    if(r->command->synchronize(kIODirectionIn)!=kIOReturnSuccess)return fail();
    OSSynchronizeIO();drainPassiveRX(static_cast<unsigned>(R::count));
    if(a->background!=b||!r->active||!r->lease||r->engine.failure)return fail();
    // Linux ath9k_hw_channel_change / ar5008_hw_rfbus_req/done: with
    // all queues and DMA proven idle, acquire the RF bus before retuning.
    auto write=[&](uint32_t off,uint32_t value){return r->engine.stopped&&r->engine.busMasterOff&&
        !(_pci->configRead16(kIOPCIConfigCommand)&4U)&&Ath9k::Ath9kKernelMMIO::write32(_powerMap,off,value);};
    if(!write(0x997c,1))return fail();
    uint32_t grant=0;unsigned poll=0;
    for(;poll<1000;++poll){
        if(!passiveRead32(this,0x9c20,&grant)||Ath9k::AR9002RXPreflight::suspicious(grant)){
            (void)write(0x997c,0);return fail();}
        if(grant&1U)break;
        powerDelay(this,10);}
    if(!(grant&1U)){
        uint32_t released=1;
        // No synth/PHY write has happened yet. A readable, released RF bus
        // permits the existing full-reset fallback after this proven stop.
        if(poll==1000&&write(0x997c,0)&&passiveRead32(this,0x997c,&released)&&!released)return 0;
        (void)write(0x997c,0);return fail();}
    bool ok=true;uint32_t synth=0;
    ok=passiveRead32(this,0x9874,&synth)&&!Ath9k::AR9002RXPreflight::suspicious(synth)&&
        write(0x9874,(synth&0xc0000000U)|Ath9k::AR9287ChannelPlan::synthLow30(uint16_t(2407+5*channel)));
    for(size_t i=0;ok&&i<rf.registers.count;++i){const auto &op=rf.registers.entries[i];uint32_t old=0;
        ok=passiveRead32(this,op.offset,&old)&&!Ath9k::AR9002RXPreflight::suspicious(old)&&write(op.offset,Ath9k::RegisterPlan::apply(old,op));}
    uint32_t delay=0;ok=ok&&passiveRead32(this,0x9914,&delay)&&!Ath9k::AR9002RXPreflight::suspicious(delay);
    if(ok)powerDelay(this,(delay&0x3fffU)/10U+100U);
    uint32_t request=1;
    if(!write(0x997c,0)||!passiveRead32(this,0x997c,&request)||request!=0||!ok)return fail();
    c->channel=channel;c->waiting=false;r->stationRequested=r->stationConfigured=r->scanTX=false;
    r->station.disable();r->engine.station=r->engine.ackEnabled=r->engine.hardwareDecrypt=false;
    _iqIntegratedReport.channelFrequencyMHz=2407U+5U*channel;
    _iqIntegratedReport.iqValid=_iqIntegratedReport.asyncIQ.report.iqValid=channel==b->home;
    if(!recyclePassiveRX(false))return fail();
    setProperty("Ath9kBackgroundFastChannel",channel,8);
    setProperty("Ath9kBackgroundFastSwitches",++r->fastChannelSwitches,64);return 1;
}
