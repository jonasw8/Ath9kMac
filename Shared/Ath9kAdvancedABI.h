#pragma once
#include "Ath9kControlABI.h"
#define ATH9K_ADVANCED_ABI 4U
#define ATH9K_ADVANCED_SELECTOR 7U
#define ATH9K_ADVANCED_FRAME 2304U
/* Userspace Ready watchdog: radio bring-up, IQ retry and event delivery. */
#define ATH9K_ADV_AUTH_PREPARATION_SECONDS 105U
enum Ath9kAdvancedOperation {Ath9kAdvQuery=0,Ath9kAdvAcquire=1,Ath9kAdvScan=2,
    Ath9kAdvAuthenticate=3,Ath9kAdvAssociate=4,Ath9kAdvManagement=5,Ath9kAdvEAPOL=6,
    Ath9kAdvKey=7,Ath9kAdvPort=8,Ath9kAdvEvent=9,Ath9kAdvDisconnect=10,Ath9kAdvRelease=11,Ath9kAdvCancelScan=12};
enum Ath9kAdvancedEvent {Ath9kEventNone=0,Ath9kEventManagement=1,Ath9kEventEAPOL=2,
    Ath9kEventTXStatus=3,Ath9kEventBSS=4,Ath9kEventScanDone=5,Ath9kEventReady=6,
    Ath9kEventAssociated=7,Ath9kEventDisconnected=8,Ath9kEventOverflow=9,Ath9kEventChannelChanged=10};
/* ScanDone echoes the request cookie. Zero result also accepts older drivers. */
enum Ath9kScanResult {Ath9kScanComplete=0,Ath9kScanCancelled=1,Ath9kScanTimedOut=2,
    Ath9kScanFailed=3,Ath9kScanSuspended=4,Ath9kScanPassiveFallback=5};
enum Ath9kAdvancedSecurity {Ath9kSecurityOpen=0,Ath9kSecurityPSK=1,Ath9kSecuritySAE=3,Ath9kSecurityEAP=4};
enum Ath9kAdvancedAlgorithm {Ath9kKeyNone=0,Ath9kKeyCCMP=1,Ath9kKeyBIPCMAC128=2};
enum Ath9kAdvancedFlags {Ath9kAdvHT=1,Ath9kAdvHT40=2,Ath9kAdvHWCCMP=4,Ath9kAdvPMF=8,
    Ath9kAdvBackground=16,Ath9kAdvActiveScan=32,Ath9kAdvPairwise=64,Ath9kAdvReassociate=128,Ath9kAdvEncrypted=256,
    Ath9kAdvContinue=512,Ath9kAdvPMKSACached=1024,Ath9kAdvPowerSave=2048,Ath9kAdvTXAMSDU=4096,Ath9kAdvRXCCMP=8192,Ath9kAdvFT=16384,
    Ath9kAdvScanInclude5GHz=32768,Ath9kAdvFTOverDS=65536};
typedef struct Ath9kAdvancedRequest {
    uint32_t version,size,operation,generation,token,association,flags,channel;
    int32_t secondary;
    uint32_t security,keyIndex,algorithm,sequenceLength,dataLength,ssidLength,scanChannelMaskHigh;
    uint32_t powerLimitTwiceDb,scanChannelMask; /* low bits; high bits require Ath9kAdvScanInclude5GHz */
    uint64_t cookie;
    uint8_t bssid[6];char country[2];uint8_t ssid[32],data[ATH9K_ADVANCED_FRAME];
} Ath9kAdvancedRequest;
typedef struct Ath9kAdvancedReply {
    uint32_t version,size,generation,token,association,eventType,eventFlags,channel;
    uint32_t security,phase,linkUp,capabilities,ssidLength,dataLength,errorStatus,eventSerial;
    uint64_t cookie;int32_t rssi,secondary;uint32_t rxChannelMask,txChannelMask;
    uint8_t mac[6],bssid[6];char country[2];uint8_t reserved[2],ssid[32],data[ATH9K_ADVANCED_FRAME];
} Ath9kAdvancedReply;
#ifdef __cplusplus
static_assert(sizeof(Ath9kAdvancedRequest)==2424,"advanced request layout");
static_assert(sizeof(Ath9kAdvancedReply)==2440,"advanced reply layout");
#else
_Static_assert(sizeof(Ath9kAdvancedRequest)==2424,"advanced request layout");
_Static_assert(sizeof(Ath9kAdvancedReply)==2440,"advanced reply layout");
#endif

/* Pairwise RSN EAPOL-Key responses with a 16-byte MIC. M2 carries the
 * association IEs; the final M4 has Secure set and no key data. */
static inline unsigned Ath9kPairwiseResponse(const uint8_t *p,size_t n)
{
    if(!p||n<99||p[1]!=3||p[4]!=2)return 0;
    if(((unsigned)p[2]<<8|p[3])!=n-4||((unsigned)p[97]<<8|p[98])!=n-99)return 0;
    const unsigned info=((unsigned)p[5]<<8)|p[6];
    if((info&~7U)==0x0308U&&n==99)return 4;
    if((info&~7U)==0x0108U&&n>99)return 2;
    return 0;
}
