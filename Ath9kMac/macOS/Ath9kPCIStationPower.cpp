#include "Ath9kRuntime.hpp"
#include "../Hardware/Families/AR9002/AR9287StationPower.hpp"
namespace StationPower=Ath9k::AR9287StationPower;
namespace StationPS=Ath9k::PowerSave;

bool Ath9kPCIDevice::stationPowerRead32(void *ctx,uint32_t off,uint32_t *value){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    const bool allowed=StationPower::writable(off)||off==0x7044||off==0x804c||off==0x8050;
    const bool ok=r&&value&&allowed&&r->lease&&d->_devicePowerOn&&!d->_systemSleeping&&!d->_passivePowerBlocked&&
        d->_pci&&d->_powerMap&&(d->_pci->configRead16(kIOPCIConfigCommand)&2U)&&
        Ath9k::Ath9kKernelMMIO::read32(d->_powerMap,off,value)&&(off==0x804c||off==0x8050||!Ath9k::AR9002RXPreflight::suspicious(*value));
    if(!ok&&r)r->stationPowerFailedOffset=off;
    return ok;
}
bool Ath9kPCIDevice::stationPowerWrite32(void *ctx,uint32_t off,uint32_t value){
    auto *d=static_cast<Ath9kPCIDevice *>(ctx);auto *r=d?d->_passiveRX:nullptr;
    const bool ok=r&&r->lease&&StationPower::writable(off)&&d->_devicePowerOn&&!d->_systemSleeping&&!d->_passivePowerBlocked&&
        !d->_recoveryUncertain&&d->_pci&&d->_powerMap&&(d->_pci->configRead16(kIOPCIConfigCommand)&2U)&&
        Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,value);
    if(!ok&&r)r->stationPowerFailedOffset=off;
    return ok;
}
bool Ath9kPCIDevice::wakeStationRadio(){
    auto *r=_passiveRX;if(!r||(!r->radioDozing&&!r->stationPowerBit))return true;
    const StationPower::Bus bus{this,stationPowerRead32,stationPowerWrite32,passiveBusMaster,powerDelay};
    if(r->radioDozing){
        if(!StationPower::wake(bus))return false;
        r->radioDozing=false;++r->powerSave.wakes;
    }
    // Like Linux set_power_awake, clear the self-generated-frame PM bit
    // after every hardware wake. The AP stays in PS until a PM=0 Null ACK.
    if(r->stationPowerBit){
        if(!StationPower::clearPM(bus))return false;
        r->stationPowerBit=false;
    }
    return true;
}
bool Ath9kPCIDevice::serviceStationPowerSave(uint64_t now){
    auto *r=_passiveRX;if(!r||!r->powerSave.enabled)return true;
    auto &ps=r->powerSave;if(ps.phase==StationPS::Phase::Failed)return false;
    if((ps.phase==StationPS::Phase::Entering||ps.phase==StationPS::Phase::Exiting)&&now>=ps.deadline){
        ps.phase=StationPS::Phase::Failed;++ps.failures;return false;}
    if(!r->stationLink||r->rfKillBlocked||r->txBlocked||_recoveryUncertain||_passivePowerBlocked)return true;
    const bool busy=r->txCount||r->txInFlight||r->station.pendingProbe||
        (r->nextKeepaliveMs&&now>=r->nextKeepaliveMs);
    const bool eligible=!r->nfWaiting&&!r->periodicNF.pending&&!_iqIntegratedReport.asyncIQ.pending&&
        _iqIntegratedReport.iqValid&&ps.beacon.valid&&
        (!_control||(!_control->scan&&!_control->csaPending&&!_control->cancel));
    if(ps.servicePeriod&&now>=ps.eospDeadline){
        ++ps.triggerTimeouts;ps.servicePeriod=false;ps.exitNeeded=true;
    }
    const auto wanted=ps.wanted(now,busy,eligible);
    if(wanted==StationPS::Null::None){
        const auto &sta=r->station;
        if(ps.phase!=StationPS::Phase::Dozing||!eligible||busy||ps.servicePeriod||
           now<ps.nextTrigger||now<ps.beacon.seenMs||now-ps.beacon.seenMs>uint64_t(ps.beacon.intervalTU)*2048U/1000U||
           !sta.uapsdRequested||!sta.qosActive()||!sta.htPeer.uapsd||sta.config.externalMLME)return true;
        if(!wakeStationRadio())return false;
        auto *p=r->managementScratch;
        if(r->station.header(p,sizeof(r->managementScratch),0x11c8)!=24)return false;
        p[24]=p[25]=0;
        if(!enqueueStationControl(p,26))return false;
        r->txPowerNull[r->txHead]=StationPS::Null::Trigger;ps.trigger(now);
        return true;
    }
    ps.servicePeriod=false;
    if(r->txOutstanding()>=R::txCapacity)return true;
    if(wanted==StationPS::Null::Enter){
        if(!wakeStationRadio())return false;
        const StationPower::Bus bus{this,stationPowerRead32,stationPowerWrite32,passiveBusMaster,powerDelay};
        uint64_t tsf=0;StationPS::Schedule schedule;
        if(!StationPower::tsf(bus,tsf))return false;
        if(!StationPS::schedule(ps.beacon,tsf,now,_iqIntegratedReport.channelFrequencyMHz,_resetGeneration,schedule))return true;
        if(!StationPower::plan(schedule,r->stationPowerPlan)||!StationPower::program(bus,r->stationPowerPlan))return false;
        r->stationPowerTimers=true;r->stationPowerScheduleGeneration=_resetGeneration;
    }
    const auto n=r->station.header(r->managementScratch,sizeof(r->managementScratch),wanted==StationPS::Null::Enter?0x1148:0x0148);
    if(!n||!enqueueStationControl(r->managementScratch,n))return false;
    r->txPowerNull[r->txHead]=wanted;ps.queued(wanted,now);return true;
}
void Ath9kPCIDevice::sleepStationRadio(){
    auto *r=_passiveRX;if(!r||!r->active||!r->lease||!r->stationLink||r->engine.failure||
        !r->powerSave.enabled||r->powerSave.phase!=StationPS::Phase::Dozing||r->powerSave.exitNeeded||
        r->radioDozing||r->powerSave.servicePeriod||!r->stationPowerTimers||r->stationPowerScheduleGeneration!=_resetGeneration||
        r->txInFlight||r->txCount||r->nfWaiting||r->periodicNF.pending||_iqIntegratedReport.asyncIQ.pending||
        !_iqIntegratedReport.iqValid||_passivePowerBlocked||_systemSleeping||!_devicePowerOn||_recoveryUncertain||
        (_control&&(_control->scan||_control->csaPending||_control->cancel)))return;
    const E::Bus engine{this,passiveRead32,stationWrite32,passiveBusMaster,powerDelay};
    if(!T::idle(engine,r->txQueues))return;
    const StationPower::Bus bus{this,stationPowerRead32,stationPowerWrite32,passiveBusMaster,powerDelay};
    // A callback can change hardware even when reporting failure. Mark the
    // lease before clearing FORCE_WAKE so every later MMIO path forces wake.
    r->radioDozing=r->stationPowerBit=true;
    if(StationPower::doze(bus)){++r->powerSave.dozes;return;}
    r->powerSave.phase=StationPS::Phase::Failed;++r->powerSave.failures;
    if(!wakeStationRadio())E::fail(r->engine,r->stationPowerFailedOffset,"station-power-wake-failed");
}
