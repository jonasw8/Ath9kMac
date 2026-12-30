#include "Ath9kRuntime.hpp"
#include "../Hardware/Families/AR9002/AR9287PCIePower.hpp"
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMpowerState.h>

bool Ath9kPCIDevice::configurePCIePower(bool sleep){
    auto *r=_passiveRX;
    if(!_devicePowerOn||!_pci||!_powerMap||_recoveryUncertain||!r||r->active||r->lease||
       r->retainedForSafety||(_pci->configRead16(kIOPCIConfigCommand)&6U)!=2U||
       (r->engine.busMasterAttempted&&!r->engine.stopped))return false;
    if(_chip&&!_chip->pcie){
        setProperty("Ath9kPCIeChipPowerStatus","conventional-pci");
        return true;
    }
    const Ath9k::AR9287PCIePower::Bus bus{this,
        [](void *ctx,uint32_t off,uint32_t *v)->bool{
            auto *d=static_cast<Ath9kPCIDevice *>(ctx);
            return (off==0x4004||off==0x4014)&&Ath9k::Ath9kKernelMMIO::read32(d->_powerMap,off,v);},
        [](void *ctx,uint32_t off,uint32_t value)->bool{
            auto *d=static_cast<Ath9kPCIDevice *>(ctx);
            return (off==0x4004||off==0x4014||off==0x4040||off==0x4044)&&
                Ath9k::Ath9kKernelMMIO::write32(d->_powerMap,off,value);},powerDelay};
    const bool ok=Ath9k::AR9287PCIePower::run(bus,sleep);
    setProperty("Ath9kPCIeChipPowerStatus",ok?(sleep?"d3-workarounds-applied":"d0-serdes-workarounds-applied"):"chip-power-program-failed");
    if(!ok){_recoveryUncertain=true;_hardwareLifecycle.recoveryUncertain();}
    return ok;
}

bool Ath9kPCIDevice::initializeDevicePower(){
    if(!_pci||!_iqWorkLoop||_devicePMRegistered)return false;
    PMinit();
    static IOPMPowerState states[2]={
        {1,0,0,0,0,0,0,0,0,0,0,0},
        {1,kIOPMDeviceUsable,kIOPMPowerOn,kIOPMPowerOn,0,0,0,0,0,0,0,0}
    };
    _pci->joinPMtree(this);
    if(registerPowerDriver(this,states,2)!=kIOReturnSuccess){PMstop();return false;}
    _devicePMRegistered=true;
    // IOPCIFamily owns PCI config save/restore and D0/D3 transitions. Request
    // its advertised sleep state through the public API, never raw PMCSR.
    const bool capable=_pci->hasPCIPowerManagement();
    const bool enabled=capable&&_pci->enablePCIPowerManagement()==kIOReturnSuccess;
    setProperty("Ath9kDevicePMRegistered",true);
    setProperty("Ath9kPCISleepPMEnabled",enabled);
    setProperty("Ath9kPCIEPowerOwner","IOPCIFamily");
    changePowerStateTo(1);
    return true;
}
void Ath9kPCIDevice::stopDevicePower(){
    if(_devicePMRegistered){PMstop();_devicePMRegistered=false;}
}
IOReturn Ath9kPCIDevice::setPowerState(unsigned long ordinal,IOService *device){
    if(device!=this||ordinal>1||_serviceStopping||!_iqWorkLoop)return kIOPMAckImplied;
    (void)_iqWorkLoop->runAction(devicePowerAction,this,&ordinal);
    return kIOPMAckImplied;
}
IOReturn Ath9kPCIDevice::devicePowerAction(OSObject *owner,void *arg,void *,void *,void *){
    auto *d=static_cast<Ath9kPCIDevice *>(owner);
    const bool on=*static_cast<unsigned long *>(arg)!=0;
    if(on==d->_devicePowerOn)return kIOReturnSuccess;
    ++d->_devicePowerTransitions;
    if(d->_familyStation){
        d->familyPower(on);
        d->setProperty("Ath9kDevicePowerOn",on);
        d->setProperty("Ath9kDevicePowerTransitions",static_cast<UInt64>(d->_devicePowerTransitions),32);
        return kIOReturnSuccess;
    }
    if(!on){
        // Stop before acknowledging the parent, while BAR/config are still
        // accessible. A root notification arriving later is idempotent.
        d->quiesceForPower();
        if(d->_passiveRX&&!d->_recoveryUncertain&&!d->_passiveRX->retainedForSafety)
            (void)d->configurePCIePower(true);
        d->_devicePowerOn=false;
    }else{
        d->_devicePowerOn=true;
        if(!d->_systemSleeping){
            d->_passivePowerBlocked=false;
            if(d->_control)d->controlPowerResume();
            else if(d->_operationalRecoverable)(void)d->resumeOperationalRX();
        }
    }
    d->setProperty("Ath9kDevicePowerOn",on);
    d->setProperty("Ath9kDevicePowerTransitions",static_cast<UInt64>(d->_devicePowerTransitions),32);
    return kIOReturnSuccess;
}
