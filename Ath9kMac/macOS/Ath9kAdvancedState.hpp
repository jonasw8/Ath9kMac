#pragma once
#include "../../Shared/Ath9kAdvancedABI.h"
#include <IOKit/IOLib.h>
struct Ath9kBackgroundState;
struct Ath9kAdvancedState {
    Ath9kBackgroundState *background=nullptr;
    static void *operator new(size_t n) noexcept{return IOMalloc(n);}
    static void operator delete(void *p) noexcept{if(p)IOFree(p,sizeof(Ath9kAdvancedState));}
    void *owner=nullptr;uint32_t token=0,association=0,nextToken=0,eventSerial=0;
    uint32_t security=0,flags=0,authAlgorithm=0;uint64_t assocCookie=0,authCookie=0,scanSerial=0;
    enum ScanState {ScanIdle,ScanRunning,ScanFinished,ScanQueued} scanState=ScanIdle;
    uint64_t scanCookie=0;
    Ath9kScanResult scanResult=Ath9kScanComplete;
    struct DeferredScan {
        bool pending=false,active=false;
        uint16_t channels=0;
        uint8_t length=0,ssid[32]={};
    } deferredScan;
    bool bridgingLegacy=false,active=false,readyPending=false,associatePending=false,authorizeRequested=false,m4Acknowledged=false;
    bool associatedNotified=false,roamHold=false,fatal=false;uint64_t roamDeadline=0;
    uint64_t m4Cookie=0;unsigned m4Length=0;bool m4AwaitingPTK=false;
    uint8_t m4Frame[192]={};
    void clearM4(){m4Cookie=0;m4Length=0;m4AwaitingPTK=m4Acknowledged=false;bzero(m4Frame,sizeof(m4Frame));}
    uint64_t scanDoneEvents=0,authRequests=0,authFramesQueued=0,authResponses=0,associationResponses=0;
    struct SAETXStats {uint64_t submitted=0,acked=0,noACK=0;};
    SAETXStats saeTX[2]; // Commit, Confirm
    uint64_t saeSuperseded=0;
    uint16_t lastAuthStatus=0,lastAssociationStatus=0;
    uint8_t authFrame[1024]={};unsigned authLength=0;
    uint8_t associationIEs[1024]={};unsigned associationIELength=0;
    uint64_t assocComebackAt=0,assocComebackLimit=0;
    static constexpr unsigned capacity=64;
    Ath9kAdvancedReply events[capacity];unsigned head=0,count=0;uint64_t droppedBSS=0,overflows=0;
    void clearEvents(){head=count=0;if(scanState==ScanQueued)scanState=ScanFinished;}
};

#include "../Hardware/80211/AssociationComeback.hpp"
