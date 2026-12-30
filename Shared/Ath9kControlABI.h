#pragma once
#include <stdint.h>
#include <stddef.h>
#include "Ath9kChannels.h"

/* Fixed, pointer-free ABI shared by the kext, CLI and app. No secrets in replies.
 * Scalars/descriptors/async methods and arbitrary register access are absent. */
#define ATH9K_CONTROL_ABI 1U
#define ATH9K_CONTROL_TYPE 0x41394b31U
#define ATH9K_CONTROL_MAX_BSS 32U
#define ATH9K_CONTROL_PAGES 4U
#define ATH9K_STATUS_PAGE 0x41545000U
#define ATH9K_LINK_INFO_SELECTOR 8U
#define ATH9K_LINK_INFO_ABI 1U
#define ATH9K_CHANNEL_PLAN_SELECTOR 9U
#define ATH9K_CHANNEL_PLAN_ABI 1U
enum Ath9kControlSelector { Ath9kGetStatus=0, Ath9kScan=1, Ath9kConnect=2,
    Ath9kDisconnect=3, Ath9kSetCountry=4, Ath9kForget=5, Ath9kCancelScan=6 };
enum Ath9kSecurityType { Ath9kOpen=0, Ath9kWPA2PSK=1, Ath9kUnsupportedSecurity=2 };
enum Ath9kRadioPhase { Ath9kIdle=0, Ath9kPreparing=1, Ath9kScanning=2,
    Ath9kConnecting=3, Ath9kConnected=4, Ath9kSleeping=5, Ath9kRadioError=6 };
enum Ath9kCapability { Ath9kCapScan=1U, Ath9kCapConnect=2U, Ath9kCapWPA2=4U,
    Ath9kCapHT20=8U, Ath9kCapCSA=16U, Ath9kCapControlledRoam=32U,
    Ath9kCapPowerSave=64U, Ath9kCap5GHz=128U, Ath9kCapActiveScan=256U, Ath9kCapTXAMSDU=512U, Ath9kCapHT40=1024U, Ath9kCapHardwareCCMP=2048U, Ath9kCapBackgroundScan=4096U, Ath9kCapContinuousRoam=8192U, Ath9kCapExternalSecurity=16384U,
    /* Bits 15..19 belong to the advanced HT profile. */
    Ath9kCapHardwareRXCCMP=1U<<20, Ath9kCapMoreBSS=1U<<26, Ath9kCapActiveVisits=1U<<27, Ath9kCapFTOverDS=1U<<28, Ath9kCapRRMActive=1U<<29,
    Ath9kCapRegulatoryPower=1U<<30 }; /* Allows requests up to 63 half-dBm, always clamped. */
enum Ath9kProfileFlags { Ath9kHT20=1U, Ath9kAutoReconnect=2U, Ath9kPowerSave=4U, Ath9kTXAMSDU=8U, Ath9kHT40Plus=16U, Ath9kHT40Minus=32U, Ath9kHardwareCCMP=64U };
enum Ath9kScanFlags { Ath9kScanActive=1U,Ath9kScanBackground=2U,Ath9kScanInclude5GHz=4U };
enum Ath9kBSSRadioFlags { Ath9kBSSHT40Plus=16U,Ath9kBSSHT40Minus=32U,
    Ath9kBSSChannelProvisional=1U<<26,Ath9kBSSDFSClient=1U<<27 };
/* BSS security advertisement details. */
enum Ath9kBSSSecurityFlags {
    Ath9kBSSRSN=1U<<11, Ath9kBSSWPA1=1U<<12, Ath9kBSSLegacyPrivacy=1U<<13,
    Ath9kBSSTKIP=1U<<14, Ath9kBSSGCMP=1U<<15, Ath9kBSSOWE=1U<<16,
    Ath9kBSSSuiteB=1U<<17, Ath9kBSSInvalidSecurityIE=1U<<18, Ath9kBSSCCMP=1U<<19,
    Ath9kBSSCCMP256=1U<<20, Ath9kBSSRSNPSK=1U<<21,
    Ath9kBSSRSNGroupCCMP=1U<<22, Ath9kBSSRSNGroupTKIP=1U<<23,
    Ath9kBSSRSNPairwiseCCMP=1U<<24, Ath9kBSSRSNPairwiseTKIP=1U<<25
};
typedef struct Ath9kControlRequest {
    uint32_t version, size, flags, expectedGeneration;
    uint32_t channel, security, ssidLength, powerLimitTwiceDb;
    uint8_t ssid[32], bssid[6]; char country[2];
    uint8_t pmk[32];
    uint32_t reserved[8];
} Ath9kControlRequest;
typedef struct Ath9kControlBSS {
    uint64_t seenMs;
    uint32_t channel, security, ssidLength, flags;
    int32_t rssi;
    uint8_t bssid[6], ssid[32], reserved[6];
} Ath9kControlBSS;
typedef struct Ath9kControlReply {
    uint32_t version, size, generation, requestSerial;
    uint32_t phase, channel, linkUp, scanning, networkCount, scanSerial;
    uint32_t rxChannelMask, txChannelMask, secure, iqValid, pmOn, capabilities;
    uint32_t ssidLength, powerLimitTwiceDb, csaCount, roamCount;
    uint8_t ssid[32], bssid[6]; char country[2];
    char phaseName[32], lastError[96];
    Ath9kControlBSS networks[ATH9K_CONTROL_MAX_BSS];
} Ath9kControlReply;

/* Older readers receive the original page. Only GetStatus with the exact
 * tag consumes reserved[0] and reserved[1] as scan and request serials. */
static inline int Ath9kReadScanPage(const Ath9kControlRequest *q,uint32_t selector,
                                   uint32_t generation,uint32_t scan,uint32_t serial,const char country[2])
{
    if(selector==Ath9kGetStatus&&(q->flags&0xffffff00U)==ATH9K_STATUS_PAGE){
        const unsigned page=q->flags&255U;
        if(!page||page>=ATH9K_CONTROL_PAGES)return -1;
        for(unsigned i=2;i<8;++i)if(q->reserved[i])return -1;
        if(generation!=q->expectedGeneration||scan!=q->reserved[0]||serial!=q->reserved[1]||
           country[0]!=q->country[0]||country[1]!=q->country[1])return -2;
        return (int)page;
    }
    for(unsigned i=0;i<8;++i)if(q->reserved[i])return -1;
    return 0;
}
static inline void Ath9kRequestScanPage(Ath9kControlRequest *q,const Ath9kControlReply *r,unsigned page)
{
    q->flags=ATH9K_STATUS_PAGE|page;
    q->expectedGeneration=r->generation;
    q->reserved[0]=r->scanSerial;q->reserved[1]=r->requestSerial;
    q->country[0]=r->country[0];q->country[1]=r->country[1];
}
/* Optional read-only snapshot. A zero rate means no data frame was sampled. */
typedef struct Ath9kLinkInfo {
    uint32_t version, size, generation, channelWidthMHz;
    uint32_t rxRateKbps, txRateKbps;
    uint8_t bssid[6], channel, reserved;
} Ath9kLinkInfo;

/* Read-only channel permissions in Ath9kChannels.h order. The existing
 * control/advanced reply masks remain 2.4 GHz for older clients. */
enum Ath9kBandCapability { Ath9kBand2GHzHT20=1U, Ath9kBand2GHzHT40=2U,
                          Ath9kBand5GHzHT20=4U, Ath9kBand5GHzHT40=8U };
typedef struct Ath9kChannelPlan {
    uint32_t version,size,generation,bandCapabilities;
    uint64_t rxMask,txMask;
} Ath9kChannelPlan;
static inline int Ath9kChannelPlanValid(const Ath9kChannelPlan *plan,size_t bytes,uint32_t generation)
{
    return bytes==sizeof(*plan)&&plan->size==sizeof(*plan)&&plan->version==ATH9K_CHANNEL_PLAN_ABI&&
        plan->generation==generation&&!(plan->bandCapabilities&~15U)&&
        !(plan->rxMask>>(Ath9kChannels2GHz+Ath9kChannels5GHz))&&!(plan->txMask&~plan->rxMask);
}
#ifdef __cplusplus
static_assert(sizeof(Ath9kControlRequest)==136, "control request ABI changed");
static_assert(sizeof(Ath9kControlBSS)==72, "BSS ABI changed");
static_assert(offsetof(Ath9kControlBSS,reserved)+6==sizeof(Ath9kControlBSS), "wire BSS must have no implicit tail padding");
static_assert(offsetof(Ath9kControlReply,networks)==248, "wire reply header changed");
static_assert(sizeof(Ath9kControlReply)==2552, "control reply ABI changed");
static_assert(sizeof(Ath9kControlReply)<4096, "reply must fit IOKit inband transport");
static_assert(sizeof(Ath9kLinkInfo)==32, "link info ABI changed");
static_assert(sizeof(Ath9kChannelPlan)==32, "channel plan ABI changed");
#else
_Static_assert(sizeof(Ath9kControlRequest)==136, "request ABI changed");
_Static_assert(sizeof(Ath9kControlReply)==2552, "reply ABI changed");
_Static_assert(sizeof(Ath9kLinkInfo)==32, "link info ABI changed");
_Static_assert(sizeof(Ath9kChannelPlan)==32, "channel plan ABI changed");
#endif
