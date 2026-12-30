#ifndef ATH9K_STATION_HAL_H
#define ATH9K_STATION_HAL_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { AthFamilyBufferBytes=4096, AthFamilyLegacyDescriptorBytes=128,
       AthFamilyTxStatusCount=64, AthFamilyTxStatusBytes=36, AthFamilyTxDoneOffset=32,
       AthFamilyRxDoneOffset=44,
       AthFamilyLegacyRxDoneOffset=48, AthFamilyLegacyTxDoneOffset=92,
       AthFamilyTxQueues=4, AthFamilyTxDepth=8 };
struct AthFamilyHAL;
struct AthFamilyRadioStats {
    unsigned antennaUpdates,btScheme,mciMessages;
    unsigned btHandles,btPriority,btRealtime,btUpdates,btIgnored,wireSamples,wireReleases;
    bool wirePriority,wireScanning;
    bool antennaActive,mciActive,paprdActive;
    unsigned paprdTrained,paprdFailures;
    unsigned thermalUpdates,thermalSkipped,thermalMask,thermalRaw;
    unsigned powerCeiling,descriptorCeiling,antennaSamples,antennaSkipped;
};
void ath_family_radio_stats(const struct AthFamilyHAL *,struct AthFamilyRadioStats *);
// Optional transfer for non-coherent GPM mappings. Offsets relative to MCI page.
typedef bool (*AthFamilyGPMTransfer)(void *,bool,uint32_t,uint8_t *,unsigned);
void ath_family_set_gpm_transfer(struct AthFamilyHAL *,AthFamilyGPMTransfer);
struct AthFamilyProfiles {
    uint32_t iniChecks,iniMismatch,chainReductions,wowRestores;
    uint8_t iniMode,iniCount;
    bool clkreq,wowSaved,awow;
    uint32_t awowEntries;
};
struct AthFamilyQueueSnapshot {
    uint32_t status,enabled,disabled,cbr,misc,ready,shutdown,observation,tsf;
};
void ath_family_kiwi(struct AthFamilyHAL *,bool clkreq,bool awow);
void ath_family_profiles(const struct AthFamilyHAL *,struct AthFamilyProfiles *);
bool ath_family_queue_clock(struct AthFamilyHAL *,uint32_t *,uint32_t *);
bool ath_family_queue_snapshot(struct AthFamilyHAL *,uint8_t,struct AthFamilyQueueSnapshot *);
void ath_family_aspm(struct AthFamilyHAL *,bool enabled,uint32_t latency);
void ath_family_bt_block(struct AthFamilyHAL *,bool);
bool ath_family_bt_wiring(struct AthFamilyHAL *,bool,bool);
bool ath_family_options(struct AthFamilyHAL *,bool antenna,bool bt,uint64_t address,uint8_t *page);
struct AthFamilyBus {
    void *context;
    bool (*read)(void *,uint32_t,uint32_t *);
    bool (*write)(void *,uint32_t,uint32_t);
    bool (*memoryOnly)(void *);
};
struct AthFamilyBoard {
    uint16_t domain,macVersion,oemFlags;
    uint8_t mac[6],revision,rxChains,txChains,rxStatusBytes,rxHigh,rxLow;
    bool enhanced,band2GHz,band5GHz,ht,ht40,shortGI20,ar9485,pllPowerSave,ar9565,ccmpRX,ccmpTX,rxLDPC,rxSTBC,firstOTP;
    bool ht5GHz,ht40_5GHz,cusRX;
};
struct AthFamilyANI {
    uint32_t cycles,busy,receive,transmit;
    uint8_t ofdmLevel,cckLevel,beaconRSSI;
    bool beaconRSSIValid;
};
struct AthFamilyRX {
    uint32_t timestamp;
    bool fastClock;
    uint16_t bytes;
    uint8_t rssi,rate,keyIndex,phyCode;
    uint8_t errors;
    bool more,bad,cryptoOnly,aggregate,moreAggregate,wide,shortGI,authenticatedCCMP;
};
enum {
    AthFamilyRXCRC=1U, AthFamilyRXPHY=2U, AthFamilyRXDecrypt=4U, AthFamilyRXMIC=8U
};
struct AthFamilyEDCA { uint16_t cwMin,cwMax,txop; uint8_t aifs; };
enum AthFamilyAggregate { AthFamilySingle, AthFamilyAggregateFirst, AthFamilyAggregateMiddle, AthFamilyAggregateLast };
struct AthFamilyTXPlan {
    uint8_t rates[4],tries[4];
    uint16_t duration[4];
    uint8_t ctsRate,ctsSeries,ac,wideSeries,sgiSeries;
    uint8_t aggregate,delimiters;
    uint16_t aggregateLength;
    uint64_t nextDescriptor;
    bool noAck,hardwareCCMP,ldpc,rts;
    uint8_t stbcSeries;
    uint8_t paprdMask;
    bool reduceChains;
};
enum {
    AthFamilyTXNoACK=1U, AthFamilyTXFiltered=2U, AthFamilyTXUnderrun=4U,
    AthFamilyTXDescriptor=8U, AthFamilyTXExpired=16U, AthFamilyTXLimit=32U
};
struct AthFamilyTX {
    uint32_t timestamp;
    uint8_t finalSeries,retries,errors,baTID;
    bool acked,blockAck,exhausted;
    uint16_t baSequence;
    uint64_t baBitmap;
};
enum AthFamilyResult { AthFamilyPending, AthFamilyComplete, AthFamilyFault };
enum AthFamilyNFResult { AthFamilyNFMeasurementPending, AthFamilyNFLoadPending, AthFamilyNFLoaded, AthFamilyNFFault };
enum {
    AthFamilyIRQHandled=1U, AthFamilyIRQFatal=2U, AthFamilyIRQBaseband=4U,
    AthFamilyIRQRXOverrun=8U, AthFamilyIRQRXEOL=16U, AthFamilyIRQTXTimeout=32U,
    AthFamilyIRQCompletionTimeout=64U, AthFamilyIRQHostFatal=128U,
    AthFamilyIRQParity=256U, AthFamilyIRQAccess=512U,
    AthFamilyIRQGTT=1024U, AthFamilyIRQCST=2048U
};
struct AthFamilyIRQ {
    uint32_t flags,syncCause,pending,watchdog;
    uint64_t retriedReads;
};
struct AthFamilyIRQLine { uint32_t asyncCause,asyncMask,syncCause,syncMask; };

struct AthFamilyHAL *ath_family_create(const struct AthFamilyBus *bus);
bool ath_family_9287_closed(struct AthFamilyHAL *,uint16_t center,uint32_t boundary,const uint32_t data[2][32]);
bool ath_family_9287_image(const struct AthFamilyHAL *,uint16_t *image,size_t words);
void ath_family_destroy(struct AthFamilyHAL *);
int ath_family_attach(struct AthFamilyHAL *,uint16_t vendor,uint16_t product,uint16_t subvendor,
                      uint16_t subsystem,
                      uint16_t macVersion,uint8_t minimumRevision,uint8_t maximumRevision,
                      bool pcie,struct AthFamilyBoard *);
int ath_family_tune(struct AthFamilyHAL *,uint16_t frequency,bool ht,int8_t secondary,uint8_t ctl,uint8_t power,
                    uint64_t txStatusAddress);
/* Shared AR9287: initial station calibration only. Scan/CSA/fast visits
 * retain their own time limits. All times are monotonic milliseconds. */
enum { AthFamily9287InitialMaxMs=72000 };
struct AthFamily9287Calibration {
    const char *stage;
    uint64_t started,stepStarted;
    uint32_t elapsed,agc,timing,mode,diag,phy,valid;
    unsigned nfSamples,nfRefreshes,iqStarts,adcStarts,retries,invalidIQ,timeouts;
    uint32_t triggerAGC,firstTimeoutAGC,firstTimeoutTiming,rxMask,calMask;
    unsigned rxFrames,retryRXBase,iqCCK,iqOFDM,iqHT;
    bool rxSeen,nfRefreshing,retryPending;
    // Current-tune evidence only. Neither flag constitutes a valid IQ sample.
    uint64_t targetBeaconMs;
    bool iqDeferred,iqParked;
};
int ath_family_tune_9287_station(struct AthFamilyHAL *,uint16_t frequency,bool ht,int8_t secondary,
                                 uint8_t ctl,uint8_t power,uint64_t txStatusAddress);
int ath_family_9287_initial_step(struct AthFamilyHAL *,struct AthFamily9287Calibration *,uint64_t nowMs);
/* Managed 20 MHz association only. No probe, CTS or ACK during acquisition. */
int ath_family_tune_dfs_client(struct AthFamilyHAL *,uint16_t frequency,bool ht,uint8_t ctl,
                               uint8_t power,uint64_t txStatusAddress,const uint8_t bssid[6]);
int ath_family_tune_background(struct AthFamilyHAL *,uint16_t frequency,uint8_t ctl,uint8_t power,
                                uint64_t txStatusAddress,bool *fast);
uint32_t ath_family_last_failed_register(const struct AthFamilyHAL *);
const char *ath_family_calibration_storage(const struct AthFamilyHAL *);
const char *ath_family_ar9565_rx_iq_status(const struct AthFamilyHAL *);
bool ath_family_dynack(struct AthFamilyHAL *,unsigned us,unsigned *floor,unsigned *cap);
bool ath_family_tx_idle(struct AthFamilyHAL *);
bool ath_family_tx_quiet(struct AthFamilyHAL *);
bool ath_family_tx_edca(struct AthFamilyHAL *,const struct AthFamilyEDCA *parameters);
bool ath_family_ccmp_tx(struct AthFamilyHAL *,const uint8_t *key,const uint8_t *bssid);
bool ath_family_pause_rx_keys(struct AthFamilyHAL *);
bool ath_family_ccmp_rx(struct AthFamilyHAL *,const uint8_t *const keys[5],const uint8_t bssid[6],bool tx);
void ath_family_cache_home_calibration(struct AthFamilyHAL *,bool save);
bool ath_family_wake(struct AthFamilyHAL *);
bool ath_family_sleep(struct AthFamilyHAL *);
bool ath_family_power_window(struct AthFamilyHAL *,bool sleep);
bool ath_family_magic_sleep(struct AthFamilyHAL *);
bool ath_family_wow_patterns(struct AthFamilyHAL *,bool magic,bool beaconMiss,bool disconnect,bool unicast);
bool ath_family_wow_triggers(struct AthFamilyHAL *,bool magic,bool beaconMiss,bool disconnect);
bool ath_family_wow_sleep(struct AthFamilyHAL *,bool magic,bool beaconMiss);
uint32_t ath_family_magic_resume(struct AthFamilyHAL *);
bool ath_family_paprd_request(struct AthFamilyHAL *,bool);
int ath_family_paprd_next(struct AthFamilyHAL *);
bool ath_family_paprd_finish(struct AthFamilyHAL *,uint8_t mask,bool success);
/* 1 alive, 0 verified MAC/BB hang, negative if a register cannot be trusted. */
int ath_family_check_alive(struct AthFamilyHAL *);
bool ath_family_rf_killed(struct AthFamilyHAL *);
bool ath_family_set_station(struct AthFamilyHAL *,const uint8_t bssid[6],uint16_t aid,bool ack,bool shortSlot);
bool ath_family_rx_push(struct AthFamilyHAL *,uint64_t,bool high);
bool ath_family_rx_kick(struct AthFamilyHAL *);
bool ath_family_rx_arm_edma(struct AthFamilyHAL *);
bool ath_family_rx_start(struct AthFamilyHAL *,uint64_t legacyHead,bool scan);
enum { AthSurveyOff=0, AthSurveyFFT=1, AthSurveyRadar=2 };
int ath_family_survey_stream(struct AthFamilyHAL *,bool spectral,bool radar,bool stream);
int ath_family_survey(struct AthFamilyHAL *,bool spectral,bool radar);
bool ath_family_dma_stop(struct AthFamilyHAL *);
bool ath_family_cold_stop(struct AthFamilyHAL *);
bool ath_family_configure_msi(struct AthFamilyHAL *,bool enabled);
void ath_family_irq_line(const struct AthFamilyHAL *,struct AthFamilyIRQLine *);
bool ath_family_irq_enable(struct AthFamilyHAL *,bool sharedLine);
bool ath_family_irq_polling(struct AthFamilyHAL *);
struct AthFamilyIRQ ath_family_irq_service(struct AthFamilyHAL *);
bool ath_family_rx_descriptor(void *,uint64_t link,uint64_t data);
enum AthFamilyResult ath_family_rx_done(uint32_t done);
enum AthFamilyResult ath_family_rx_status(struct AthFamilyHAL *,const void *,struct AthFamilyRX *);
/* Link two fully prepared A-MPDUs before handing an idle legacy QCU to hardware. */
bool ath_family_link_legacy_tail(struct AthFamilyHAL *,void *tail,uint64_t next);
bool ath_family_tx_descriptor(struct AthFamilyHAL *,void *,uint64_t data,uint16_t bufferLength,
                              uint16_t airLength,const struct AthFamilyTXPlan *);
bool ath_family_tx_start(struct AthFamilyHAL *,uint8_t ac,uint64_t);
/* Read-only observation before a legacy TX timeout reset. */
struct AthFamilyTXQueueState {
    uint32_t pointer,pending;
    bool enabled;
};
bool ath_family_legacy_tx_queue(struct AthFamilyHAL *,uint8_t ac,struct AthFamilyTXQueueState *);
unsigned ath_family_legacy_tx_series(uint32_t done);
enum AthFamilyResult ath_family_tx_done(struct AthFamilyHAL *,uint32_t done,const char **reason);
enum AthFamilyResult ath_family_tx_peek(struct AthFamilyHAL *,const void *,uint8_t *ac,const char **reason);
enum AthFamilyResult ath_family_tx_complete(struct AthFamilyHAL *,const void *,
                                             const struct AthFamilyTXPlan *,struct AthFamilyTX *);
int ath_family_calibrate(struct AthFamilyHAL *,bool longcal);
// Only the station timer owns this transaction. Discard on a channel reset.
struct AthFamilyIQRefresh {
    uint64_t since;
    uint32_t coefficient[2];
    uint8_t phase,attempts,mask;
};
enum { AthIQPending=0, AthIQUpdated=1, AthIQRetained=2 };
int ath_family_9287_refresh(struct AthFamilyHAL *,struct AthFamilyIQRefresh *,uint64_t now);
bool ath_family_restart_periodic_calibration(struct AthFamilyHAL *);
void ath_family_ani_beacon(struct AthFamilyHAL *,int8_t rssi);
void ath_family_ani_clear_beacon(struct AthFamilyHAL *);
unsigned ath_family_coexist_delay(const struct AthFamilyHAL *,uint64_t nowMs);
bool ath_family_coexist_tick(struct AthFamilyHAL *,uint64_t nowMs);
bool ath_family_ani(struct AthFamilyHAL *,struct AthFamilyANI *);
enum AthFamilyNFResult ath_family_nf_step(struct AthFamilyHAL *,uint32_t *agcControl);
#ifdef __cplusplus
}
#endif
#endif
