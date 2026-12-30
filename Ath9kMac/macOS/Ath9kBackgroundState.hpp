#pragma once
#include "Ath9kPassiveRXResources.hpp"
#include "Ath9kSecuritySession.hpp"
// An off-channel visit preserves the association and security epoch on heap.
// Only the PCI owner performs stop/reset/INI and reclaims DMA ownership.
struct Ath9kBackgroundState {
    static void *operator new(size_t n) noexcept{return IOMalloc(n);}
    static void operator delete(void *p) noexcept{if(p)IOFree(p,sizeof(Ath9kBackgroundState));}
    enum Phase {Idle,Enter,Leaving,Away,Returning,Exit,Home,ChannelSwitch} phase=Idle;
    Ath9k::Station::State station;
    Ath9k::RXReorder::State reorder;
    Ath9k::BlockAck::State blockAck;
    Ath9k::LegacyRateControl::State legacy;
    Ath9k::HTRateControl::State ht;
    Ath9kSecuritySession *security=nullptr;
    Ath9k::PowerSave::State power;
    Ath9k::AR9287ADCDC::State adc;
    uint32_t iq[2]={},dc[2]={};uint64_t iqTime=0,deadline=0,totalDeadline=0,visits=0;
    Ath9k::ActiveScan::State probe;bool fast=false,activeRequested=false;
    bool passiveFallback=false,fullRetuneOnly=false;
    bool repeatSparse=false,secondPass=false;
    uint16_t remaining=0;uint8_t home=0;unsigned attempts=0;
    bool waiting=false,acked=false,detached=false,cancel=false;
    bool targetBeacon=false;
    ~Ath9kBackgroundState(){if(security)delete security;}
};
