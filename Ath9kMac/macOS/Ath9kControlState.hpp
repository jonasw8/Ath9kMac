#pragma once
#include "../Hardware/80211/HTCoexistence.hpp"
#include "../Hardware/80211/RadioDiscovery.hpp"
#include "../Hardware/80211/ActiveScan.hpp"
#include "../Hardware/Families/AR9002/AR9287Regulatory.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IOTimerEventSource.h>

enum class Ath9kConnectionStage : uint8_t {
    Radio, Beacon, Authentication, Association, WPA2Message1, WPA2Message3, WPA2Message4
};

// One AR9287 scan, independent of the lifetime passive RX statistics.
// Publish only counts and 2.4 GHz channel masks, never SSIDs or addresses.
struct Ath9kScanCoverage {
    bool running=false,background=false,menuSweep=false;
    uint16_t visited=0,heard=0,twice=0,probed=0,expired=0,revisited=0;
    uint32_t beacons=0,responses=0,rejected=0,malformed=0;
    uint32_t missingChannel=0,adjacent=0,refreshedSlots[ATH9K_CONTROL_PAGES]={};
    static_assert(ATH9K_CONTROL_MAX_BSS<=32,"refresh mask must cover every driver cache slot");
    uint64_t started=0;
    static uint16_t bit(unsigned ch){
        return ch>=1&&ch<=13?uint16_t(1U<<(ch-1)):0;
    }
    void begin(uint64_t now,bool linked,bool fullMenu){
        *this=Ath9kScanCoverage();
        running=true;background=linked;menuSweep=fullMenu;started=now;
    }
    void received(unsigned ch,bool response){
        const auto mask=bit(ch);
        visited|=mask;twice|=heard&mask;heard|=mask;
        if(response)++responses;else ++beacons;
    }
};

struct Ath9kControlState {
    Ath9k::HTCoexistence::State coexist;
    static void *operator new(size_t n) noexcept{return IOMalloc(n);}
    static void operator delete(void *p) noexcept{if(p)IOFree(p,sizeof(Ath9kControlState));}
    Ath9k::RadioDiscovery::Cache cache;
    Ath9k::ActiveScan::State activeScan;
    Ath9kScanCoverage coverage;
    // Heap-owned scratch: no large per-channel register plan on kernel stack.
    Ath9k::AR9287PowerControl::Plan channelPlan;
    Ath9k::AR9287Regulatory::Coverage channels;
    bool channelsPrepared=false;
    unsigned preparedPowerLimit=0;
    Ath9kControlRequest profile={};
    unsigned requestedPower=0;
    uint8_t powerSources=0;
    IOTimerEventSource *timer=nullptr;
    bool attached=false,owned=false,legacy=false,profileValid=false,scan=false;
    bool connectedOnce=false;
    Ath9kConnectionStage connectionStage=Ath9kConnectionStage::Radio;
    bool pending=false,waiting=false,restore=false,roaming=false,cancel=false;
    bool scanCancelled=false,scanPassiveFallback=false,singleChannelScan=false;
    bool wakeReconnect=false,forget=false,csaPending=false,csaQuiet=false;
    bool disconnectTXPending=false;
    uint64_t disconnectDeadline=0;
    uint32_t phase=Ath9kIdle,serial=0,scanSerial=0,csaCount=0,roamCount=0;
    uint16_t rxMask=0,txMask=0,remainingMask=0;
    uint8_t channel=1,csaChannel=0,csaLimit=255;
    char country[3]={'0','0',0},error[96]={};
    uint64_t initialRadioDeadline=0;
    uint64_t scanDeadline=0,readyDeadline=0,dwellDeadline=0,linkLostSince=0,lastRoam=0,csaAt=0,lastNow=0;
    uint64_t scanProbeDeadline=0,scanProbeLimit=0;
    uint64_t scanHoldDeadline=0;
    uint32_t scanHoldGeneration=0;
    uint64_t scanHoldReuses=0;
    uint64_t beaconCounter=0,lastBeaconAt=0;
    unsigned roamAttempts=0;
    ~Ath9kControlState(){volatile uint8_t *p=reinterpret_cast<volatile uint8_t *>(&profile);
        for(size_t i=0;i<sizeof(profile);++i)p[i]=0;}
};
