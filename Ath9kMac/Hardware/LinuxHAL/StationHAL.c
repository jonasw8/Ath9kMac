#include "StationHAL.h"
#include "OEMProfiles.h"
#include "ath9k/hw.h"
#include "ath9k/hw-ops.h"
#include "ath9k/ar9003_mac.h"
#include "ath9k/ar9002_phy.h"
#include "MCIActivity.h"
#include "ath9k/Antenna.inc"
#include "../../../Shared/Ath9kChannels.h"

#include "OspreyProfile.h"

struct AthFamilyChannel {
    struct ieee80211_channel ieee;
    struct ath9k_channel radio;
    struct ath9k_hw_cal_data calibration;
};

struct AthFamilyHAL {
    struct ath_hw hw;
    struct ath_ant_comb antenna;
    struct AthFamilyRadioStats features;
    struct AthMCIActivity activity;
    struct AthWireActivity wire;
    uint32_t chainReductions,wowRestores,awowEntries;
    bool wantAWOW,passiveBBSeen;
    bool wowPhySaved,wowPhyBit;
    uint64_t nextStatusQuery;
    bool btBlocked,wireConfirmed,cusLNA;
    bool wantBT,antennaAllowed,wantPAPRD,paprdBlocked;
    uint8_t survey;
    uint8_t paprdPending,paprdRetries;
    uint32_t mciAddress;
    uint8_t *mciPage;
    AthFamilyGPMTransfer gpmTransfer;
    uint32_t gpmSnapshot[64];
    struct device device;
    struct ieee80211_hw ieee;
    struct AthFamilyChannel channels[2],*current;
    struct ath9k_hw_cal_data homeCalibration;
    struct reg_dmn_pair_mapping pair;
    struct ar9003_txs txStatusScratch[AthFamilyTxStatusCount];
    struct AthFamilyBus bus;
    uint8_t queues,rxKeyMask;
    uint16_t homeFrequency,homeFlags;
    uint16_t beaconRSSIFixed;
    uint32_t failedRegister,srev;
    uint64_t irqReadRetries;
    bool failed,attached,tuned,enhanced,transmit,ar9485,nfLoading,fastReady;
    uint8_t dfsPeer[6];
    bool dfsClient,dfsAuthorized,dynamicTiming;
    u32 savedTimeout,savedSlot,savedControl;
    bool ar9565,ht2GHz,ht40,ht5GHz,ht40_5GHz,ccmpRX;
    bool txKeyDirty,txKeyReady,rxKeyDirty,beaconRSSIValid;
};

enum { FamilyCCMPIndex=4 };

_Static_assert(sizeof(struct ar9003_txs)==AthFamilyTxStatusBytes,"EDMA TX status ABI");
_Static_assert(offsetof(struct ar9003_txs,status8)==AthFamilyTxDoneOffset,"EDMA TX DONE offset");
_Static_assert(offsetof(struct ar9003_rxs,status11)==AthFamilyRxDoneOffset,"EDMA RX DONE offset");
_Static_assert(sizeof(struct ar9003_txc)==AthFamilyLegacyDescriptorBytes,"EDMA TX control ABI");
_Static_assert(sizeof(struct ath_desc)<=AthFamilyLegacyDescriptorBytes,"legacy descriptor ABI");
_Static_assert(offsetof(struct ar5416_desc,ds_rxstatus8)==AthFamilyLegacyRxDoneOffset,"legacy RX DONE offset");
_Static_assert(offsetof(struct ar5416_desc,ds_txstatus9)==AthFamilyLegacyTxDoneOffset,"legacy TX DONE offset");

static struct AthFamilyHAL *radio(void *hardware)
{
    return container_of(hardware,struct AthFamilyHAL,hw);
}
static bool poisoned(uint32_t v)
{
    return v==0xdeadbeefU||v==0xbaadf00dU||v==0xfeeefeeeU;
}
static void failed(struct AthFamilyHAL *r,uint32_t reg)
{
    if(!r->failed)r->failedRegister=reg;
    r->failed=true;
}
static void mask_interrupts(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    ath9k_hw_kill_interrupts(ah);
    if(ah->msi_enabled||r->ar9485||r->ar9565){
        REG_WRITE(ah,AR_INTR_PRIO_ASYNC_ENABLE(ah),0);
        REG_WRITE(ah,AR_INTR_PRIO_ASYNC_MASK(ah),0);
        (void)REG_READ(ah,AR_INTR_PRIO_ASYNC_ENABLE(ah));
    }
    if(r->ar9485){
        REG_WRITE(ah,AR_INTR_PRIO_SYNC_ENABLE(ah),0);
        REG_WRITE(ah,AR_INTR_PRIO_SYNC_MASK(ah),0);
        (void)REG_READ(ah,AR_INTR_PRIO_SYNC_ENABLE(ah));
    }
}
static bool interrupt_gate_closed(struct AthFamilyHAL *r,u32 reg)
{
    if(REG_READ(&r->hw,reg)==0)return true;
    if(r->ar9485)failed(r,reg);
    return false;
}
static bool interrupts_masked(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    return interrupt_gate_closed(r,AR_IER)&&
        interrupt_gate_closed(r,AR_INTR_ASYNC_ENABLE(ah))&&
        interrupt_gate_closed(r,AR_INTR_SYNC_ENABLE(ah))&&
        ((!ah->msi_enabled&&!r->ar9485&&!r->ar9565)||interrupt_gate_closed(r,AR_INTR_PRIO_ASYNC_ENABLE(ah)))&&
        (!r->ar9485||interrupt_gate_closed(r,AR_INTR_PRIO_SYNC_ENABLE(ah)))&&!r->failed;
}
static bool irq_status_register(const struct ath_hw *ah,u32 reg)
{
    return reg==AR_INTR_ASYNC_CAUSE(ah)||reg==AR_INTR_SYNC_CAUSE(ah)||
        reg==AR_ISR||reg==AR_ISR_RAC||(reg>=AR_ISR_S0&&reg<=AR_ISR_S5)||
        (reg>=AR_ISR_S0_S&&reg<=AR_ISR_S5_S(ah));
}
static u32 port_read(void *hardware,u32 reg)
{
    struct AthFamilyHAL *r=radio(hardware);
    uint32_t value;
    if (r->failed) return UINT32_MAX;
    if ((reg&3)||!r->bus.read(r->bus.context,reg,&value)||poisoned(value)||
        (value==UINT32_MAX&&reg==AR_PHY_AGC_CONTROL(&r->hw))) {
        failed(r,reg);
        return UINT32_MAX;
    }
    // IRQ status can never legitimately report all bits set. An isolated
    // all-ones read must not become a PCI fault after applying a bit mask.
    if(value==AR_INTR_SPURIOUS&&irq_status_register(&r->hw,reg)){
        ++r->irqReadRetries;
        if(!r->bus.read(r->bus.context,reg,&value)||value==AR_INTR_SPURIOUS||poisoned(value)){
            failed(r,reg);
            return UINT32_MAX;
        }
    }
    return value;
}
static void port_write(void *hardware,u32 value,u32 reg)
{
    struct AthFamilyHAL *r=radio(hardware);
    if(!r->failed&&((reg&3)||!r->bus.write(r->bus.context,reg,value)))failed(r,reg);
    if(!r->failed&&r->hw.macIniRecording)observe_osprey(&r->hw,reg,value);
}
static u32 port_rmw(void *hardware,u32 reg,u32 set,u32 clear)
{
    const u32 value=(port_read(hardware,reg)&~clear)|set;
    port_write(hardware,value,reg);
    return value;
}
static void port_multiread(void *hardware,u32 *reg,u32 *values,u16 count)
{
    for(u16 i=0;i<count;++i)values[i]=port_read(hardware,reg[i]);
}
static void port_no_buffer(void *hardware){(void)hardware;}
static bool port_eeprom(struct ath_common *common,u32 word,u16 *value)
{
    struct ath_hw *ah=common->ah;
    if(word>0xfff)return false;
    (void)REG_READ(ah,AR5416_EEPROM_OFFSET+(word<<AR5416_EEPROM_S));
    const u32 reg=AR_EEPROM_STATUS_DATA(ah);
    if(!ath9k_hw_wait(ah,reg,AR_EEPROM_STATUS_DATA_BUSY|AR_EEPROM_STATUS_DATA_PROT_ACCESS,0,AH_WAIT_TIMEOUT))
        return false;
    const u32 raw=REG_READ(ah,reg);
    if(raw==UINT32_MAX||radio(ah)->failed||(raw&AR_EEPROM_STATUS_DATA_ABSENT_ACCESS))return false;
    *value=MS(raw,AR_EEPROM_STATUS_DATA_VAL);
    return true;
}
static const struct ath_bus_ops busOps={.ath_bus_type=ATH_PCI,.eeprom_read=port_eeprom};

struct AthFamilyHAL *ath_family_create(const struct AthFamilyBus *io)
{
    if(!io||!io->read||!io->write||!io->memoryOnly)return NULL;
    struct AthFamilyHAL *r=ath_port_allocate(sizeof(*r),true);
    if(r)r->bus=*io;
    return r;
}
void ath_family_destroy(struct AthFamilyHAL *r)
{
    if(!r)return;
    ath_port_devfree(&r->device);
    ath_port_free(r);
}
uint32_t ath_family_last_failed_register(const struct AthFamilyHAL *r)
{
    return r->failedRegister;
}
const char *ath_family_calibration_storage(const struct AthFamilyHAL *r)
{
    switch(r->hw.ar9300_nvram_source){
    case AR9300_NVM_EEPROM:return "eeprom";
    case AR9300_NVM_OTP:return "otp";
    case AR9300_NVM_PLATFORM:return "platform";
    default:return r->attached&&!r->enhanced?"eeprom":"unvalidated";
    }
}
const char *ath_family_ar9565_rx_iq_status(const struct AthFamilyHAL *r)
{
    switch(r->hw.ar9565_rx_iq){
    case AR9565_RXIQ_PROGRAMMED:return "programmed";
    case AR9565_RXIQ_LOW_SIGNAL:return "skipped-low-signal";
    case AR9565_RXIQ_SATURATED:return "skipped-saturation";
    default:return "pending";
    }
}

static unsigned calibrationPiers(const uint8_t *frequency,unsigned maximum)
{
    unsigned count=0;
    for(;count<maximum&&frequency[count]!=AR5416_BCHAN_UNUSED;++count)
        if(!frequency[count]||(count&&frequency[count]<=frequency[count-1]))return 0;
    return count;
}

static bool validCurve(const uint8_t *curve,const uint8_t *previous)
{
    const unsigned last=AR5416_PD_GAIN_ICEPTS-1;
    for(unsigned i=1;i<=last;++i)if(curve[i]<curve[i-1])return false;
    const unsigned low=previous?max(curve[0],previous[0]):curve[0];
    const unsigned high=previous?min(curve[last],previous[last]):curve[last];
    if(curve[last]-curve[0]>=2*AR5416_MAX_PWR_RANGE_IN_HALF_DB)return false;
    return high>=low+2;
}

bool ath_family_9287_closed(struct AthFamilyHAL *r,uint16_t center,uint32_t boundary,const uint32_t data[2][32])
{
    if(!r||!r->attached||!data||!AR_SREV_9287(&r->hw)||!r->bus.memoryOnly(r->bus.context)||
       r->hw.eeprom.map9287.baseEepHeader.openLoopPwrCntl||center<2412||center>2472)return false;
    memcpy(r->hw.mac9287PDADC,data,sizeof(r->hw.mac9287PDADC));
    r->hw.mac9287Boundary=boundary;
    r->hw.mac9287PreparedCenter=center;
    return true;
}
bool ath_family_9287_image(const struct AthFamilyHAL *r,uint16_t *image,size_t words)
{
    _Static_assert(sizeof(struct ar9287_eeprom)==727,"AR9287 PCI layout");
    if(!r||!image||!r->attached||!AR_SREV_9287(&r->hw)||words!=sizeof(struct ar9287_eeprom)/2)return false;
    memcpy(image,&r->hw.eeprom.map9287,words*2);
    return true;
}

static bool validLegacyCalibration(struct ath_hw *ah,bool is2GHz)
{
    if(AR_SREV_9287(ah)){
        const struct ar9287_eeprom *e=&ah->eeprom.map9287;
        const struct base_eep_ar9287_header *b=&e->baseEepHeader;
        const unsigned n=calibrationPiers(e->calFreqPier2G,AR9287_NUM_2G_CAL_PIERS);
        const unsigned mask=e->modalHeader.xpdGain;
        if(!is2GHz||!n||le16_to_cpu(b->length)<sizeof(*e)-1||
           (b->txMask!=1&&b->txMask!=3)||(b->rxMask!=1&&b->rxMask!=3)||
           !mask||mask>15||e->modalHeader.pdGainOverlap>15||b->openLoopPwrCntl>1||
           (!b->openLoopPwrCntl&&(b->pwrTableOffset < -5||b->pwrTableOffset>58)))return false;
        for(unsigned i=0;i<n;++i){
            if(e->calFreqPier2G[i]<100||e->calFreqPier2G[i]>200)return false;
            for(unsigned chain=0;chain<2;++chain){
                if(b->openLoopPwrCntl||!(b->txMask&BIT(chain)))continue;
                const struct cal_data_per_freq_ar9287 *data=&e->calPierData2G[chain][i].calDataClose;
                for(unsigned g=0;g<(unsigned)hweight8(mask);++g)
                    if(data->pwrPdg[g][0]>126||(!data->pwrPdg[g][0]&&!data->vpdPdg[g][0]))return false;
            }
        }
        return true;
    }
    if(AR_SREV_9285(ah)){
        if(!is2GHz)return false;
        const struct ar5416_eeprom_4k *eep=&ah->eeprom.map4k;
        const unsigned count=calibrationPiers(eep->calFreqPier2G,ARRAY_SIZE(eep->calFreqPier2G));
        const unsigned gainMask=eep->modalHeader.xpdGain;
        const unsigned gains=hweight8(gainMask);
        if(le16_to_cpu(eep->baseEepHeader.length)<(sizeof(*eep)&~1U)||!count||
           !gains||gains>AR5416_EEP4K_NUM_PD_GAINS||gainMask>15||eep->modalHeader.pdGainOverlap>15)return false;
        for(unsigned i=0;i<count;++i)
            for(unsigned gain=0;gain<gains;++gain)
                if(!validCurve(eep->calPierData2G[0][i].pwrPdg[gain],
                               i?eep->calPierData2G[0][i-1].pwrPdg[gain]:NULL))return false;
        return true;
    }

    const struct ar5416_eeprom_def *eep=&ah->eeprom.def;
    const unsigned count=is2GHz?calibrationPiers(eep->calFreqPier2G,ARRAY_SIZE(eep->calFreqPier2G)):
        calibrationPiers(eep->calFreqPier5G,ARRAY_SIZE(eep->calFreqPier5G));
    const struct modal_eep_header *modal=&eep->modalHeader[is2GHz?1:0];
    const unsigned gainMask=modal->xpdGain;
    const unsigned gains=hweight8(gainMask);
    if(le16_to_cpu(eep->baseEepHeader.length)<offsetof(struct ar5416_eeprom_def,ctlData)||
       !count||!gains||gainMask>15||modal->pdGainOverlap>15)return false;
    if(OLC_FOR_AR9280_20_LATER(ah))return true;
    for(unsigned chain=0;chain<AR5416_MAX_CHAINS;++chain){
        if(!(eep->baseEepHeader.txMask&BIT(chain)))continue;
        const struct cal_data_per_freq *data=is2GHz?eep->calPierData2G[chain]:eep->calPierData5G[chain];
        for(unsigned i=0;i<count;++i)
            for(unsigned gain=0;gain<gains;++gain)
                if(!validCurve(data[i].pwrPdg[gain],i?data[i-1].pwrPdg[gain]:NULL))return false;
    }
    return true;
}

void ath_family_kiwi(struct AthFamilyHAL *r,bool clkreq,bool awow)
{
    if(!r)return;
    r->hw.macKiwiClkReq=clkreq;
    r->wantAWOW=awow;
}
void ath_family_profiles(const struct AthFamilyHAL *r,struct AthFamilyProfiles *out)
{
    if(!r||!out)return;
    const struct ath_hw *ah=&r->hw;
    *out=(struct AthFamilyProfiles){
        .iniChecks=ah->macIniChecks,.iniMismatch=ah->macIniMismatch,
        .iniMode=ah->macIniMode,.iniCount=ah->macIniCount,.clkreq=!r->failed&&ah->macKiwiProfile==1,
        .awow=!r->failed&&ah->macKiwiProfile==2,.awowEntries=r->awowEntries,
        .chainReductions=r->chainReductions,.wowRestores=r->wowRestores,.wowSaved=r->wowPhySaved
    };
}
void ath_family_aspm(struct AthFamilyHAL *r,bool enabled,uint32_t latency)
{
    r->hw.aspm_enabled=enabled;
    r->hw.config.aspm_l1_fix=enabled&&latency!=UINT32_MAX?latency:0;
}
int ath_family_attach(struct AthFamilyHAL *r,uint16_t vendor,uint16_t product,uint16_t subvendor,
                      uint16_t subsystem,
                      uint16_t macVersion,uint8_t minimumRevision,uint8_t maximumRevision,
                      bool pcie,struct AthFamilyBoard *board)
{
    if(!r||!board||r->attached||r->device.allocations||vendor!=ATHEROS_VENDOR_ID||
       !r->bus.memoryOnly(r->bus.context))return -EINVAL;
    r->failed=false;r->failedRegister=0;
    const uint32_t srev=port_read(&r->hw,0x4020);
    const bool extended=(srev&255)==255;
    const unsigned version=extended?(srev&0xfffc0000U)>>12:(srev&0xf0)>>4;
    const unsigned revision=extended?(srev>>8)&15U:srev&7U;
    const bool siliconPCIe=extended?!(srev&AR_SREV_TYPE2_HOST_MODE):version==AR_SREV_VERSION_5416_PCIE;
    if (!srev||srev==UINT32_MAX||r->failed||version!=macVersion||
        siliconPCIe!=pcie||revision<minimumRevision||revision>maximumRevision)return -ENODEV;

    struct ath_hw *ah=&r->hw;
    ah->common.ah=ah;ah->common.ops=&ah->reg_ops;ah->common.bus_ops=&busOps;
    ah->common.hw=ah->hw=&r->ieee;ah->dev=&r->device;
    ah->common.rx_bufsize=AthFamilyBufferBytes;
    memset(ah->common.bssidmask,255,ETH_ALEN);
    memset(ah->common.curbssid,255,ETH_ALEN);
    ah->macOsprey=product==0x0030&&pcie&&version==AR_SREV_VERSION_9300&&revision>=2&&revision<=3;
    ah->hw_version.devid=product;ah->hw_version.subvendorid=subvendor;
    const uint16_t oem=ath_family_oem(product,subvendor,subsystem);
    if(version==AR_SREV_VERSION_9485){
        const bool identified=subvendor&&subvendor!=UINT16_MAX&&subsystem&&subsystem!=UINT16_MAX;
        ah->config.pll_pwrsave=identified&&!(oem&OEM_NO_PLL_PWRSAVE)?AR_PCIE_PLL_PWRSAVE_CONTROL:0;
    }
    // ath9k/init.c: board-specific LNA wiring and EEPROM overrides must
    // be in place before ath9k_hw_init() and the first channel reset.
    r->cusLNA=product==0x0032&&(oem&(OEM_CUS198|OEM_CUS230));
    if(product==0x0032&&version==AR_SREV_VERSION_9485&&(oem&(OEM_CUS198|OEM_CUS230))){
        ah->config.xlna_gpio=9;
        ah->config.xatten_margin_cfg=true;
        ah->config.alt_mingainidx=true;
        ah->config.ant_ctrl_comm2g_switch_enable=0x000bbb88;
    }
    ah->is_pciexpress=pcie;
    ah->opmode=NL80211_IFTYPE_STATION;ah->ah_flags=AH_USE_EEPROM;
    ah->reg_ops=(struct ath_ops){
        .read=port_read,.multi_read=port_multiread,.write=port_write,.enable_write_buffer=port_no_buffer,
        .write_flush=port_no_buffer,.rmw=port_rmw,.enable_rmw_buffer=port_no_buffer,.rmw_flush=port_no_buffer,
    };
    const int err=ath9k_hw_init(ah);
    if(err||r->failed||ah->hw_version.macVersion!=version||ah->hw_version.macRev!=revision||
       ah->is_pciexpress!=pcie||!is_valid_ether_addr(ah->common.macaddr))return err?err:-ENODEV;
    if(oem&OEM_D3_L1_WAR)ah->config.pcie_waen=0x0040473b;
    if(oem&OEM_LED_ACT_HI)ah->config.led_active_high=true;
    if((oem&(OEM_AR9565_1ANT|OEM_AR9565_2ANT))&&!(oem&OEM_BT_ANT_DIV))
        ah->caps.hw_caps&=~ATH9K_HW_CAP_ANT_DIV_COMB;
    if(oem&OEM_BT_ANT_DIV)ah->caps.hw_caps|=ATH9K_HW_CAP_BT_ANT_DIV;
    r->enhanced=(ah->caps.hw_caps&ATH9K_HW_CAP_EDMA)!=0;
    if(AR_SREV_9485(ah)||AR_SREV_9565(ah)||AR_SREV_9285(ah)||AR_SREV_9287(ah))ah->caps.hw_caps&=~ATH9K_HW_CAP_5GHZ;
    if(!r->enhanced){
        if((ah->caps.hw_caps&ATH9K_HW_CAP_2GHZ)&&!validLegacyCalibration(ah,true))
            ah->caps.hw_caps&=~ATH9K_HW_CAP_2GHZ;
        if((ah->caps.hw_caps&ATH9K_HW_CAP_5GHZ)&&!validLegacyCalibration(ah,false))
            ah->caps.hw_caps&=~ATH9K_HW_CAP_5GHZ;
    }
    const bool band2=(ah->caps.hw_caps&ATH9K_HW_CAP_2GHZ)!=0;
    const bool band5=(ah->caps.hw_caps&ATH9K_HW_CAP_5GHZ)!=0;
    if(!band2&&!band5)return -EINVAL;
    if(ah->caps.rx_status_len!=(r->enhanced?48:0)||
       (r->enhanced&&(!ah->caps.rx_hp_qdepth||!ah->caps.rx_lp_qdepth)))return -EINVAL;
    const u32 txMask=ah->eep_ops->get_eeprom(ah,EEP_TX_MASK),rxMask=ah->eep_ops->get_eeprom(ah,EEP_RX_MASK);
    if(!txMask||!rxMask||(txMask&~7U)||(rxMask&~7U)||
       !(txMask&ah->caps.chip_chainmask)||!(rxMask&ah->caps.chip_chainmask))return -EINVAL;
    if((ah->caps.hw_caps&ATH9K_HW_CAP_RFSILENT)&&
       (ah->rfkill_gpio>=ah->caps.num_gpio_pins||!(ah->caps.gpio_mask&BIT(ah->rfkill_gpio))))return -EINVAL;

    struct ath9k_tx_queue_info qi={0};
    qi.tqi_aifs=2;qi.tqi_cwmin=15;qi.tqi_cwmax=1023;
    qi.tqi_qflags=TXQ_FLAG_TXINT_ENABLE|TXQ_FLAG_TXDESCINT_ENABLE|TXQ_FLAG_TXEOLINT_ENABLE|TXQ_FLAG_TXURNINT_ENABLE;
    r->queues=AthFamilyTxQueues;
    for(unsigned q=0;q<r->queues;++q){
        qi.tqi_subtype=q;
        if(ath9k_hw_setuptxqueue(ah,ATH9K_TX_QUEUE_DATA,&qi)!=(int)q||r->failed)return -EIO;
    }
    r->srev=srev;
    r->attached=true;
    r->ar9485=AR_SREV_9485(ah);
    r->ar9565=product==AR9300_DEVID_AR9565&&AR_SREV_9565(ah);
    // Both descriptor formats expose KeyIdxValid, KeyIdx and decrypt errors.
    // Advertising the capability never requests an installation on its own.
    r->ccmpRX=(ah->common.crypt_caps&ATH_CRYPT_CAP_CIPHER_AESCCM)!=0;
    const u32 modes=ah->eep_ops->get_eeprom(ah,EEP_OP_MODE);
    const bool hasHT=(ah->caps.hw_caps&ATH9K_HW_CAP_HT)!=0;
    r->ht2GHz=band2&&hasHT&&!(modes&AR5416_OPFLAGS_N_2G_HT20);
    r->ht5GHz=band5&&hasHT&&!(modes&AR5416_OPFLAGS_N_5G_HT20);
    r->ht40=r->ht2GHz&&!(modes&AR5416_OPFLAGS_N_2G_HT40);
    r->ht40_5GHz=r->ht5GHz&&!(modes&AR5416_OPFLAGS_N_5G_HT40);
    if (pcie) ath9k_hw_configpcipowersave(ah,false);
    mask_interrupts(r);
    if(r->failed||((r->ar9485||r->ar9565)&&!interrupts_masked(r)))return -EIO;

    *board=(struct AthFamilyBoard){
        .cusRX=r->ar9485&&ah->config.xlna_gpio==9&&ah->config.xatten_margin_cfg&&
            ah->config.alt_mingainidx&&ah->config.ant_ctrl_comm2g_switch_enable==0x000bbb88,
        .oemFlags=oem,.domain=ah->common.regulatory.current_rd,.macVersion=(u16)version,.revision=(u8)revision,
        .rxChains=ah->rxchainmask,.txChains=ah->txchainmask,.rxStatusBytes=ah->caps.rx_status_len,
        .rxHigh=ah->caps.rx_hp_qdepth,.rxLow=ah->caps.rx_lp_qdepth,.enhanced=r->enhanced,
        .band2GHz=band2,.band5GHz=band5,.ht=r->ht2GHz,
        .ht40=r->ht40,
        .shortGI20=(r->ht2GHz||r->ht5GHz)&&(ah->caps.hw_caps&ATH9K_HW_CAP_SGI_20),
        .ar9485=r->ar9485,
        .pllPowerSave=(ah->config.pll_pwrsave&AR_PCIE_PLL_PWRSAVE_CONTROL)!=0,
        .ar9565=r->ar9565,.ccmpRX=r->ccmpRX,
        .ccmpTX=(ah->common.crypt_caps&ATH_CRYPT_CAP_CIPHER_AESCCM)!=0,
        .rxLDPC=(ah->caps.hw_caps&ATH9K_HW_CAP_LDPC)!=0,
        .rxSTBC=AR_SREV_9280_20_OR_LATER(ah),
        .firstOTP=!AR_SREV_9580_10_OR_LATER(ah)&&(ah->ent_mode&AR_ENT_OTP_MIN_PKT_SIZE_DISABLE),
        .ht5GHz=r->ht5GHz,.ht40_5GHz=r->ht40_5GHz,
    };
    ether_addr_copy(board->mac,ah->common.macaddr);
    return 0;
}

void ath_family_radio_stats(const struct AthFamilyHAL *r,struct AthFamilyRadioStats *s)
{
    *s=r->features;
    s->thermalUpdates=r->hw.macThermalUpdates;
    s->thermalSkipped=r->hw.macThermalSkipped;
    s->thermalMask=r->hw.macThermalMask;
    s->thermalRaw=r->hw.macThermalRaw;
}
// This is a policy gate only. No writes to the parent PCIe bridge.
void ath_family_bt_block(struct AthFamilyHAL *r,bool blocked)
{
    r->btBlocked=blocked;
}
bool ath_family_bt_wiring(struct AthFamilyHAL *r,bool confirmed,bool sharedAntenna)
{
    struct ath_hw *ah=&r->hw;
    r->wireConfirmed=confirmed;
    ah->common.bt_ant_diversity=sharedAntenna&&(ah->caps.hw_caps&ATH9K_HW_CAP_BT_ANT_DIV)&&
        (AR_SREV_9285(ah)||AR_SREV_9485(ah)||AR_SREV_9565(ah))&&
        ath9k_hw_ops(ah)->set_bt_ant_diversity;
    return ah->common.bt_ant_diversity;
}
bool ath_family_options(struct AthFamilyHAL *r,bool antenna,bool bt,uint64_t address,uint8_t *page)
{
    if(!r||!r->attached||r->tuned||r->failed||address>UINT32_MAX||!r->bus.memoryOnly(r->bus.context))return false;
    struct ath_hw *ah=&r->hw;
    const bool mci=(ah->caps.hw_caps&ATH9K_HW_CAP_MCI)!=0;
    if(bt&&mci&&(!page||!address||(address&4095U)||((uintptr_t)page&3U)))return false;
    r->antennaAllowed=antenna&&!bt&&(ah->caps.hw_caps&ATH9K_HW_CAP_ANT_DIV_COMB)&&
        ath9k_hw_ops(ah)->antdiv_comb_conf_get&&ath9k_hw_ops(ah)->antdiv_comb_conf_set;
    const unsigned id=ah->hw_version.devid;
    const bool wired=r->wireConfirmed&&AR_SREV_9280_20_OR_LATER(ah)&&
        (id==0x29||id==0x2a||id==0x2d||id==0x2e||id==0x30||id==0x33);
    if(bt)ah->common.bt_ant_diversity=false;
    r->wantBT=bt&&(mci||AR_SREV_9285(ah)||AR_SREV_9485(ah)||wired);
    r->mciPage=page;r->mciAddress=(uint32_t)address;
    return true;
}
static bool coexist_stop(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    if(!ah->common.btcoex_enabled)return true;
    ath9k_hw_btcoex_disable(ah);
    if(ath9k_hw_mci_is_enabled(ah)){
        ar9003_mci_cleanup(ah);
        if(REG_READ(ah,AR_BTCOEX_CTRL)!=0)return false;
    }else ath9k_hw_btcoex_deinit(ah);
    ah->common.btcoex_enabled=false;
    ah->btcoex_hw.scheme=ATH_BTCOEX_CFG_NONE;
    r->features.btScheme=0;r->features.mciActive=false;
    r->features.btRealtime=r->features.btPriority=r->features.btHandles=0;
    r->features.wirePriority=r->features.wireScanning=false;
    memset(&r->wire,0,sizeof(r->wire));
    memset(&r->activity,0,sizeof(r->activity));r->nextStatusQuery=0;
    return !r->failed;
}
static bool coexist_start(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    if(!r->wantBT||r->btBlocked)return true;
    if(!r->bus.memoryOnly(r->bus.context))return false;
    ah->common.btcoex_enabled=true;
    ath9k_hw_btcoex_init_scheme(ah);
    r->features.btScheme=ath9k_hw_get_btcoex_scheme(ah);
    switch(r->features.btScheme){
    case ATH_BTCOEX_CFG_MCI:
        ath9k_hw_btcoex_init_mci(ah);
        if(ar9003_mci_setup(ah,r->mciAddress+256,r->gpmTransfer?(void *)r->gpmSnapshot:r->mciPage+256,16,r->mciAddress)||r->failed)return false;
        r->features.mciActive=true;
        break;
    case ATH_BTCOEX_CFG_2WIRE:
        ath9k_hw_btcoex_init_2wire(ah);
        ath9k_hw_btcoex_enable(ah);
        return !r->failed;
    case ATH_BTCOEX_CFG_3WIRE:
        ath9k_hw_btcoex_init_3wire(ah);
        ath9k_hw_init_btcoex_hw(ah,0);
        break;
    default:return false;
    }
    ath9k_hw_btcoex_bt_stomp(ah,ATH_BTCOEX_STOMP_LOW);
    ath9k_hw_btcoex_enable(ah);
    return !r->failed;
}
static void mci_channels(struct ath_hw *ah)
{
    struct ath9k_channel *chan=ah->curchan;
    uint8_t mask[16]={0};
    _Static_assert(MCI_GPM_COEX_B_CHANNEL_MAP+10==sizeof(mask),"79 BT channels");
    memset(mask+MCI_GPM_COEX_B_CHANNEL_MAP,0xff,10);
    mask[15]=0x7f;
    const int center=chan->channel-2402;
    const int start=center-17-(IS_CHAN_HT40MINUS(chan)?20:0);
    const int end=center+17+(IS_CHAN_HT40PLUS(chan)?20:0);
    for(int i=0;i<79;++i)if(i>=start&&i<end)
        mask[MCI_GPM_COEX_B_CHANNEL_MAP+i/8]&=(uint8_t)~(1U<<(i&7));
    memcpy(ah->btcoex_hw.mci.wlan_channels,mask,sizeof(mask));
    ar9003_mci_send_wlan_channels(ah);
    ar9003_mci_state(ah,MCI_STATE_SEND_VERSION_QUERY);
}
unsigned ath_family_coexist_delay(const struct AthFamilyHAL *r,uint64_t now)
{
    if(!r||!r->tuned||!r->current||r->failed||!IS_CHAN_2GHZ(&r->current->radio))return 0;
    if(r->features.btScheme==ATH_BTCOEX_CFG_3WIRE)return ath_wire_delay(&r->wire,now);
    if(!r->features.mciActive)return 0;
    uint64_t edge=r->nextStatusQuery;
    for(unsigned i=0;i<8;++i)
        if((r->activity.profile[i]||r->activity.critical[i])&&r->activity.expiry[i]<edge)
            edge=r->activity.expiry[i];
    if(edge<=now)return 1;
    return edge-now>15000?15000:(unsigned)(edge-now);
}
static bool mci_service(struct AthFamilyHAL *r);
bool ath_family_coexist_tick(struct AthFamilyHAL *r,uint64_t now)
{
    if(!r||r->failed||!r->tuned||!r->current)return false;
    // The MCI expiry timer can fire before the next ANI poll. Consume the
    // due edge now instead of scheduling 1 ms wakeups until ANI runs.
    if(r->features.mciActive&&IS_CHAN_2GHZ(&r->current->radio)&&
       r->hw.power_mode==ATH9K_PM_AWAKE&&!r->nfLoading){
        const uint64_t stamp=jiffies;
        if(stamp>=r->nextStatusQuery)return mci_service(r);
        for(unsigned i=0;i<8;++i)
            if((r->activity.profile[i]||r->activity.critical[i])&&stamp>=r->activity.expiry[i])
                return mci_service(r);
        return true;
    }
    if(r->features.btScheme!=ATH_BTCOEX_CFG_3WIRE||!IS_CHAN_2GHZ(&r->current->radio))return true;
    struct ath_hw *ah=&r->hw;
    if(ah->power_mode!=ATH9K_PM_AWAKE)return true;
    struct AthWireActivity *s=&r->wire;
    if(ath_wire_due(s,now)){
        const bool high=ath9k_hw_gpio_get(ah,ah->btcoex_hw.btpriority_gpio)!=0;
        if(r->failed)return false;
        ath_wire_sample(s,now,high);
        ++r->features.wireSamples;
        r->features.wirePriority=s->priority;r->features.wireScanning=s->scanning;
        ath9k_hw_btcoex_bt_stomp(ah,s->scanning?ATH_BTCOEX_STOMP_ALL:ATH_BTCOEX_STOMP_LOW);
    }else if(ath_wire_release(s,now)){
        s->released=true;
        ++r->features.wireReleases;
        ath9k_hw_btcoex_bt_stomp(ah,ATH_BTCOEX_STOMP_NONE);
    }else return true;
    ath9k_hw_btcoex_enable(ah);
    return !r->failed;
}
void ath_family_set_gpm_transfer(struct AthFamilyHAL *r,AthFamilyGPMTransfer transfer)
{
    r->gpmTransfer=transfer;
}
// Acquire before inspecting the type, including calibration-time GPM waits.
// Never flush the entire live page back over other device-owned slots.
bool ath_port_gpm_acquire(struct ath_hw *ah,u32 off)
{
    struct AthFamilyHAL *r=radio(ah);
    if(r->failed||!r->mciPage||off>240||(off&15U))return false;
    if(r->gpmTransfer&&!r->gpmTransfer(r->bus.context,false,256+off,(u8 *)r->gpmSnapshot+off,16)){
        failed(r,AR_MCI_GPM_1);return false;
    }
    return true;
}
bool ath_port_gpm_recycle(struct ath_hw *ah,void *slot)
{
    struct AthFamilyHAL *r=radio(ah);
    const uintptr_t off=(uintptr_t)slot-(uintptr_t)ah->btcoex_hw.mci.gpm_buf+256;
    if(r->failed||!r->mciPage||off<256||off>496||(off&15U))return false;
    u8 *msg=slot;
    MCI_GPM_RECYCLE(msg);
    const unsigned word=(unsigned)off+(unsigned)sizeof(u32)*MCI_GPM_COEX_W_GPM_PAYLOAD;
    if(r->gpmTransfer&&!r->gpmTransfer(r->bus.context,true,word,msg+sizeof(u32)*MCI_GPM_COEX_W_GPM_PAYLOAD,sizeof(u32))){
        failed(r,AR_MCI_GPM_1);return false;
    }
    return true;
}
static bool mci_service(struct AthFamilyHAL *r)
{
    if(!r->features.mciActive)return true;
    struct ath_hw *ah=&r->hw;
    const uint64_t now=jiffies;
    u32 more=MCI_GPM_MORE;
    for(unsigned i=0;i<16&&more==MCI_GPM_MORE;++i){
        const u32 off=ar9003_mci_get_next_gpm_offset(ah,&more);
        if(off==MCI_GPM_INVALID)break;
        if(off>240||(off&15U)||r->failed)return false;
        u8 *msg=(u8 *)ah->btcoex_hw.mci.gpm_buf+off;
        if(MCI_GPM_TYPE(msg)==MCI_GPM_COEX_AGENT){
            const u8 op=MCI_GPM_OPCODE(msg);
            if(op==MCI_GPM_COEX_VERSION_RESPONSE)
                ar9003_mci_set_bt_version(ah,msg[MCI_GPM_COEX_B_MAJOR_VERSION],msg[MCI_GPM_COEX_B_MINOR_VERSION]);
            else if(op==MCI_GPM_COEX_STATUS_QUERY)ar9003_mci_send_wlan_channels(ah);
            else if(op==MCI_GPM_COEX_BT_PROFILE_INFO||op==MCI_GPM_COEX_BT_STATUS_UPDATE){
                if(ath_mci_event(&r->activity,msg,now))++r->features.btUpdates;
                else ++r->features.btIgnored;
            }
        }
        if(!ath_port_gpm_recycle(ah,msg))return false;
        ++r->features.mciMessages;
    }
    r->features.btPriority=ath_mci_priority(&r->activity,now,&r->features.btHandles);
    r->features.btRealtime=ath_mci_realtime(&r->activity,now);
    const bool protect=r->features.btPriority&&IS_CHAN_2GHZ(&r->current->radio);
    if(protect!=r->activity.priority){
        ath9k_hw_btcoex_bt_stomp(ah,protect?ATH_BTCOEX_STOMP_NONE:ATH_BTCOEX_STOMP_LOW);
        ath9k_hw_btcoex_enable(ah);
        r->activity.priority=protect;
    }
    if(now>=r->nextStatusQuery){
        ar9003_mci_state(ah,MCI_STATE_SEND_STATUS_QUERY);
        r->nextStatusQuery=now+15000U;
    }
    return !r->failed;
}
static int tune(struct AthFamilyHAL *r,uint16_t frequency,bool ht,int8_t secondary,uint8_t ctl,uint8_t power,
                uint64_t txStatusAddress,bool *fast,const uint8_t *dfsPeer,bool waitForRX)
{
    if(fast)*fast=false;
    const unsigned channel=Ath9kChannelFromFrequency(frequency);
    const bool band5=frequency>=5000;
    const unsigned bandCap=band5?ATH9K_HW_CAP_5GHZ:ATH9K_HW_CAP_2GHZ;
    if(!r||!r->attached||!r->bus.memoryOnly(r->bus.context)||!Ath9kChannelWidthValid(channel,secondary)||
       power>63||(ctl!=0x10&&ctl!=0x30&&ctl!=0x40&&ctl!=SD_NO_CTL)||!(r->hw.caps.hw_caps&bandCap))
        return -EINVAL;
    if(AR_SREV_9287(&r->hw)&&!r->hw.eeprom.map9287.baseEepHeader.openLoopPwrCntl){
        if(r->hw.mac9287PreparedCenter!=(int)frequency+10*secondary)return -EINVAL;
        r->hw.mac9287PreparedCenter=0;
    }
    const int extension=(int)frequency+20*secondary;
    if((ht&&!(band5?r->ht5GHz:r->ht2GHz))||
       (secondary&&(!ht||!(band5?r->ht40_5GHz:r->ht40)||!power)))return -EINVAL;
    if(dfsPeer&&(!band5||!Ath9kChannelIsDFS(channel)||secondary||!power||power>20||fast||
       (dfsPeer[0]&1U)||!(dfsPeer[0]|dfsPeer[1]|dfsPeer[2]|dfsPeer[3]|dfsPeer[4]|dfsPeer[5])))return -EINVAL;
    if(band5&&power&&(ctl==SD_NO_CTL||(!dfsPeer&&frequency>=5260&&frequency<=5700)||
       (secondary&&extension>=5260&&extension<=5700)))return -EINVAL;
    if(r->enhanced&&(!txStatusAddress||(txStatusAddress&3U)||
       txStatusAddress>UINT32_MAX-sizeof(r->txStatusScratch)))return -EINVAL;
    if(r->failed||r->nfLoading)return -EIO;
    if((r->txKeyDirty||r->rxKeyDirty)&&!ath_family_ccmp_tx(r,NULL,NULL))return -EIO;
    struct ath_hw *ah=&r->hw;
    if (!ath9k_hw_setpower(ah,ATH9K_PM_AWAKE))return -EIO;
    mask_interrupts(r);
    if(r->failed)return -EIO;
    const u16 flags=(band5?CHANNEL_5GHZ:0)|
        (ht?(CHANNEL_HT|(secondary>0?CHANNEL_HT40PLUS:secondary<0?CHANNEL_HT40MINUS:0)):0);
    const struct AthFamilyChannel *previous=r->current;
    struct AthFamilyChannel *next=&r->channels[previous==&r->channels[0]?1:0];
    const bool reuse=previous&&previous->radio.channel==frequency&&previous->radio.channelFlags==flags;
    const bool allowFast=fast&&r->fastReady&&AR_SREV_9485(ah)&&r->homeFrequency&&r->homeFlags==flags&&previous&&
        ah->curchan==&previous->radio&&previous->radio.channelFlags==flags&&
        flags==CHANNEL_HT&&previous->radio.channel!=frequency;
    r->fastReady=false;
    if(reuse)next->calibration=previous->calibration;
    else if(r->homeFrequency==frequency&&r->homeFlags==flags)next->calibration=r->homeCalibration;
    else memset(&next->calibration,0,sizeof(next->calibration));
    r->tuned=r->transmit=false;
    ah->macThermalMask=ah->macThermalRaw=0;
    r->features.descriptorCeiling=0;
    r->features.powerCeiling=power;
    next->ieee=(struct ieee80211_channel){
        .band=band5?NL80211_BAND_5GHZ:NL80211_BAND_2GHZ,.center_freq=frequency,.max_power=DIV_ROUND_UP(power,2),
        .max_reg_power=DIV_ROUND_UP(power,2),
    };
    next->radio=(struct ath9k_channel){.chan=&next->ieee,.channel=frequency,.channelFlags=flags};
    if(band5)r->pair.reg_5ghz_ctl=ctl;else r->pair.reg_2ghz_ctl=ctl;
    ah->common.regulatory.regpair=&r->pair;
    ah->common.regulatory.power_limit=power;
    ah->common.regulatory.max_power_level=0;
    ah->common.curaid=0;
    memset(ah->common.curbssid,255,ETH_ALEN);
    if(r->enhanced){
        ah->ts_ring=r->txStatusScratch;ah->ts_paddr_start=(uint32_t)txStatusAddress;
        ah->ts_paddr_end=(uint32_t)(txStatusAddress+sizeof(r->txStatusScratch));
        ah->ts_size=AthFamilyTxStatusCount;
    }
    r->features.antennaActive=false;
    if(!coexist_stop(r))return -EIO;
    if(power&&!band5&&!coexist_start(r)){coexist_stop(r);return -EIO;}
    ah->config.enable_paprd=r->wantPAPRD&&ht&&power;
    r->paprdPending=r->paprdRetries=0;
    r->paprdBlocked=r->features.paprdActive=false;
    r->features.paprdTrained=0;
    if(ah->config.enable_paprd){
        clear_bit(PAPRD_DONE,&next->calibration.cal_flags);
        ah->paprd_table_write_done=false;
    }
    ah->mac9287WaitForRX=waitForRX;
    const int result=ath9k_hw_reset(ah,&next->radio,&next->calibration,allowFast,fast);
    mask_interrupts(r);
    if(result||r->failed)return result?result:-EIO;
    // The AR9485 INI owns 0x40a4. PCI MSI Message Control is checked by
    // the PCI owner before bus mastering; verify the MAC gates here.
    if((r->ar9485||r->ar9565)&&(!interrupts_masked(r)||!r->bus.memoryOnly(r->bus.context)))return -EIO;
    if(r->ar9565)ah->ar9565_rx_iq=AR9565_RXIQ_PENDING;
    if(ah->curchan!=&next->radio||ah->caldata!=&next->calibration)return -EIO;
    memset(&ah->common.cc_survey,0,sizeof(ah->common.cc_survey));
    REG_SET_BIT(ah,AR_DIAG_SW,AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS|AR_DIAG_DECRYPT_DIS|AR_DIAG_ENCRYPT_DIS);
    if(fast&&*fast)ath9k_hw_write_associd(ah);
    if(r->failed)return -EIO;
    if(r->features.mciActive)mci_channels(ah);
    if(r->failed)return -EIO;
    if(ah->common.bt_ant_diversity&&!band5){
        ath9k_hw_set_bt_ant_diversity(ah,true);
        if(r->failed)return -EIO;
    }
    r->features.antennaActive=r->antennaAllowed&&!band5;
    r->antenna=(struct ath_ant_comb){.count=ATH_ANT_DIV_COMB_INIT_COUNT,
        .low_rssi_thresh=r->cusLNA?20:0,.fast_div_bias=r->cusLNA?3:0,.scan_start_time=jiffies};
    r->dynamicTiming=false;
    r->current=next;
    r->tuned=true;r->passiveBBSeen=false;
    r->dfsClient=dfsPeer!=NULL;r->dfsAuthorized=false;
    if(dfsPeer)ether_addr_copy(r->dfsPeer,dfsPeer);
    const bool txAllowed=power>0&&ah->common.regulatory.max_power_level>0;
    if(waitForRX){
        if(!txAllowed)return -EINVAL;
        // A reused channel can carry a pending periodic pass from a
        // previous association. The reset has already started fresh NF.
        clear_bit(LONGCAL_PENDING,&next->calibration.cal_flags);
    }
    r->transmit=txAllowed&&!waitForRX;
    return 0;
}

int ath_family_tune(struct AthFamilyHAL *r,uint16_t frequency,bool ht,int8_t secondary,uint8_t ctl,uint8_t power,
                    uint64_t txStatusAddress)
{
    return tune(r,frequency,ht,secondary,ctl,power,txStatusAddress,NULL,NULL,false);
}
int ath_family_tune_9287_station(struct AthFamilyHAL *r,uint16_t frequency,bool ht,int8_t secondary,
                                 uint8_t ctl,uint8_t power,uint64_t txStatusAddress)
{
    if(!r||!AR_SREV_9287(&r->hw)||!power||frequency>=5000)return -EINVAL;
    return tune(r,frequency,ht,secondary,ctl,power,txStatusAddress,NULL,NULL,true);
}
int ath_family_tune_dfs_client(struct AthFamilyHAL *r,uint16_t frequency,bool ht,uint8_t ctl,
                               uint8_t power,uint64_t txStatusAddress,const uint8_t bssid[6])
{
    if(!r||!bssid)return -EINVAL;
    return tune(r,frequency,ht,0,ctl,power,txStatusAddress,NULL,bssid,false);
}
int ath_family_tune_background(struct AthFamilyHAL *r,uint16_t frequency,uint8_t ctl,uint8_t power,
                                uint64_t txStatusAddress,bool *fast)
{
    return tune(r,frequency,true,0,ctl,power,txStatusAddress,fast,NULL,false);
}

int ath_family_check_alive(struct AthFamilyHAL *r)
{
    if(!r||!r->tuned||!r->current||r->failed||r->hw.power_mode!=ATH9K_PM_AWAKE)return -EIO;
    const bool alive=ath9k_hw_check_alive(&r->hw);
    return r->failed?-EIO:(alive?1:0);
}
bool ath_family_rf_killed(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    if(r->failed||!r->attached)return true;
    return (ah->caps.hw_caps&ATH9K_HW_CAP_RFSILENT)&&
           ath9k_hw_gpio_get(ah,ah->rfkill_gpio)==ah->rfkill_polarity;
}
// us=0 restores the original timing. A non-null floor/cap pair starts
// sampling. Never allow clamping by the hardware field width.
bool ath_family_dynack(struct AthFamilyHAL *r,unsigned us,unsigned *floor,unsigned *cap)
{
    if(!r||!r->tuned||r->failed||!r->current)return false;
    struct ath_hw *ah=&r->hw;
    if(!us&&!floor&&!cap){
        if(!r->dynamicTiming)return true;
        REG_WRITE(ah,AR_TIME_OUT,r->savedTimeout);
        REG_WRITE(ah,AR_D_GBL_IFS_SLOT,r->savedSlot);
        REG_RMW(ah,AR_RX_FILTER,r->savedControl,ATH9K_RX_FILTER_CONTROL);
        const u32 timeout=REG_READ(ah,AR_TIME_OUT),slot=REG_READ(ah,AR_D_GBL_IFS_SLOT);
        const u32 filter=REG_READ(ah,AR_RX_FILTER);
        if(r->failed||timeout!=r->savedTimeout||slot!=r->savedSlot||filter==UINT32_MAX||
           (filter&ATH9K_RX_FILTER_CONTROL)!=r->savedControl)return false;
        r->dynamicTiming=false;
        return true;
    }
    const unsigned clock=ah->common.clockrate;
    if(!clock||!r->transmit||r->dfsClient||!ah->common.curaid||
       !IS_CHAN_HT(&r->current->radio)||!ath_family_tx_idle(r))return false;
    const unsigned maxUs=IS_CHAN_HT40(&r->current->radio)?300:600;
    const unsigned limit=min(maxUs,(unsigned)MS(UINT32_MAX,AR_TIME_OUT_ACK)/clock);
    if(floor&&cap&&!us&&!r->dynamicTiming){
        r->savedTimeout=REG_READ(ah,AR_TIME_OUT);
        r->savedSlot=REG_READ(ah,AR_D_GBL_IFS_SLOT);
        const u32 filter=REG_READ(ah,AR_RX_FILTER);
        if(filter==UINT32_MAX||r->savedTimeout==UINT32_MAX||r->savedSlot>65535||r->failed)return false;
        r->savedControl=filter&ATH9K_RX_FILTER_CONTROL;
        const unsigned native=max((unsigned)MS(r->savedTimeout,AR_TIME_OUT_ACK),
                                  (unsigned)MS(r->savedTimeout,AR_TIME_OUT_CTS));
        *floor=(native+clock-1)/clock;
        *cap=limit;
        if(!*floor||*floor>=limit)return false;
        r->dynamicTiming=true;
        REG_SET_BIT(ah,AR_RX_FILTER,ATH9K_RX_FILTER_CONTROL);
        us=limit;
    }else if(floor||cap||!r->dynamicTiming||us>limit||us<8||
             us*clock<MS(r->savedTimeout,AR_TIME_OUT_ACK)||
             us*clock<MS(r->savedTimeout,AR_TIME_OUT_CTS))return false;
    ath9k_hw_set_ack_timeout(ah,us);
    ath9k_hw_set_cts_timeout(ah,us);
    const unsigned slot=(us-3)/2;
    ath9k_hw_setslottime(ah,max(slot,(r->savedSlot+clock-1)/clock));
    const u32 observed=REG_READ(ah,AR_TIME_OUT);
    return !r->failed&&MS(observed,AR_TIME_OUT_ACK)==us*clock&&MS(observed,AR_TIME_OUT_CTS)==us*clock;
}

bool ath_family_set_station(struct AthFamilyHAL *r,const uint8_t bssid[6],uint16_t aid,bool ack,bool shortSlot)
{
    if(!r->tuned||r->failed||aid>2007||(ack&&(!bssid||!r->transmit||ath_family_rf_killed(r))))return false;
    struct ath_hw *ah=&r->hw;
    if(r->dfsClient){
        r->dfsAuthorized=false;
        if(ack&&(r->survey!=AthSurveyRadar||memcmp(r->dfsPeer,bssid,6)))return false;
    }
    if(bssid)ether_addr_copy(ah->common.curbssid,bssid);
    else memset(ah->common.curbssid,255,ETH_ALEN);
    ah->common.curaid=aid;ath9k_hw_write_associd(ah);
    const u32 guard=AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS;
    REG_RMW(ah,AR_DIAG_SW,ack?0:guard,ack?guard:0);
    ath9k_hw_setslottime(ah,shortSlot||IS_CHAN_5GHZ(&r->current->radio)?9:20);
    if((REG_READ(ah,AR_DIAG_SW)&guard)!=(ack?0:guard)||r->failed)return false;
    r->dfsAuthorized=r->dfsClient&&ack;
    return true;
}

// Validate in the original width. The hardware fields contain inclusive
// 32-bit byte addresses. A zero link is allowed only at the tail.
static bool dma_span32(uint64_t address,unsigned length)
{
    return address && length && address<=UINT32_MAX && length-1U<=UINT32_MAX-address;
}
static bool descriptor32(uint64_t address)
{
    return !(address&127U)&&dma_span32(address,128);
}
bool ath_family_rx_push(struct AthFamilyHAL *r,uint64_t address,bool high)
{
    if(!r||!r->tuned||!r->enhanced||r->failed||!dma_span32(address,AthFamilyBufferBytes)||(address&63))return false;
    ath9k_hw_addrxbuf_edma(&r->hw,(uint32_t)address,high?ATH9K_RX_QUEUE_HP:ATH9K_RX_QUEUE_LP);
    return !r->failed;
}
bool ath_family_rx_kick(struct AthFamilyHAL *r)
{
    if(!r->tuned||r->enhanced||r->failed)return false;
    ath9k_hw_rxena(&r->hw);
    return !r->failed;
}
bool ath_family_rx_arm_edma(struct AthFamilyHAL *r)
{
    if(!r->tuned||!r->enhanced||r->failed)return false;
    ath9k_hw_rxena(&r->hw);
    return !r->failed;
}
bool ath_family_rx_start(struct AthFamilyHAL *r,uint64_t legacyHead,bool scan)
{
    if(!r||!r->tuned||r->failed||(!r->enhanced&&!descriptor32(legacyHead)))return false;
    struct ath_hw *ah=&r->hw;
    if(!r->enhanced){
        ath9k_hw_putrxbuf(ah,(uint32_t)legacyHead);
        ath9k_hw_rxena(ah);
    }
    u32 filter=ATH9K_RX_FILTER_BEACON|ATH9K_RX_FILTER_UCAST|ATH9K_RX_FILTER_MCAST|ATH9K_RX_FILTER_BCAST;
    if(!scan&&(r->current->radio.channelFlags&CHANNEL_HT))filter|=ATH9K_RX_FILTER_COMP_BAR;
    ath9k_hw_setrxfilter(ah,filter);
    REG_WRITE(ah,AR_MCAST_FIL0,UINT32_MAX);
    REG_WRITE(ah,AR_MCAST_FIL1,UINT32_MAX);
    ath9k_hw_startpcureceive(ah,scan);
    const u32 observed=REG_READ(ah,AR_RX_FILTER);
    return observed!=UINT32_MAX&&(observed&filter)==filter&&!r->failed;
}
/* A passive dwell never authorizes TX. Radar and spectral share PHY errors
 * and the FFT enable bit, so only one may own a dwell. */
int ath_family_survey(struct AthFamilyHAL *r,bool spectral,bool radar)
{
    return ath_family_survey_stream(r,spectral,radar,false);
}
int ath_family_survey_stream(struct AthFamilyHAL *r,bool spectral,bool radar,bool stream)
{
    if(!r||!r->tuned||r->failed||!r->current||r->survey)return -EINVAL;
    if((r->transmit&&(!r->dfsClient||spectral||!radar))||(!spectral&&!radar))return AthSurveyOff;
    struct ath_hw *ah=&r->hw;
    const unsigned f=r->current->radio.channel;
    const bool dfs=f>=5260&&f<=5700;
    if(dfs){
        if(!radar||!ath9k_hw_private_ops(ah)->set_radar_params)return AthSurveyOff;
    }else if(!spectral||!ath9k_hw_ops(ah)->spectral_scan_config||
             !ath9k_hw_ops(ah)->spectral_scan_trigger)return AthSurveyOff;
    const u32 filter=ath9k_hw_getrxfilter(ah);
    if(filter==UINT32_MAX||r->failed)return -EIO;
    ath9k_hw_setrxfilter(ah,filter|ATH9K_RX_FILTER_PHYRADAR|(dfs?0:ATH9K_RX_FILTER_PHYERR));
    if(r->failed)return -EIO;
    if(dfs){
        r->survey=AthSurveyRadar;
        ah->radar_conf.ext_channel=false;
        ath9k_hw_set_radar_params(ah);
    }else{
        r->survey=AthSurveyFFT;
        struct ath_spec_scan sample={.enabled=true,.short_repeat=true,.endless=stream,.count=4,.period=8,.fft_period=2};
        ath9k_hw_ops(ah)->spectral_scan_config(ah,&sample);
        if(!r->failed)ath9k_hw_ops(ah)->spectral_scan_trigger(ah);
    }
    return r->failed?-EIO:r->survey;
}
static bool dmaIdle(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    const u32 cr=REG_READ(ah,AR_CR);
    const u32 obs=REG_READ(ah,AR_OBS_BUS_1);
    if(cr==UINT32_MAX||obs==UINT32_MAX||(cr&AR_CR_RXE(ah))||(obs&AR_OBS_BUS_1_RX_STATE)||
       !interrupts_masked(r))return false;
    for(unsigned i=0;i<AR_NUM_QCU;++i)
        if(ath9k_hw_numtxpending(ah,i))return false;
    return !r->failed;
}
bool ath_family_dma_stop(struct AthFamilyHAL *r)
{
    if (!r->attached||r->failed)return false;
    struct ath_hw *ah=&r->hw;
    mask_interrupts(r);
    if(r->dynamicTiming&&!ath_family_dynack(r,0,NULL,NULL))return false;
    if(r->survey==AthSurveyFFT){
        struct ath_spec_scan off={0};
        ath9k_hw_ops(ah)->spectral_scan_config(ah,&off);
    }else if(r->survey==AthSurveyRadar)ath9k_hw_private_ops(ah)->set_radar_params(ah,NULL);
    r->survey=AthSurveyOff;
    REG_SET_BIT(ah,AR_DIAG_SW,AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS);
    ath9k_hw_setrxfilter(ah,0);
    const bool pcu=ath9k_hw_setrxabort(ah,true);
    ath9k_hw_abort_tx_dma(ah);
    bool needsReset=false;
    const bool rx=ath9k_hw_stopdmarecv(ah,&needsReset);
    r->features.antennaActive=false;
    if(!coexist_stop(r))return false;
    const bool wasTuned=r->tuned;
    r->tuned=r->transmit=false;
    // A pending PHY load requires a cold reset even if MAC DMA stopped.
    const bool idle=pcu&&rx&&!needsReset&&!r->nfLoading&&dmaIdle(r);
    r->fastReady=wasTuned&&idle;
    return idle;
}
bool ath_family_cold_stop(struct AthFamilyHAL *r)
{
    if(!r->attached||!r->bus.memoryOnly(r->bus.context))return false;
    r->failed=false;r->failedRegister=0;
    if(!coexist_stop(r))return false;
    r->tuned=r->transmit=r->fastReady=false;r->survey=AthSurveyOff;
    struct ath_hw *ah=&r->hw;
    if(REG_READ(ah,AR_SREV(ah))!=r->srev){failed(r,AR_SREV(ah));return false;}
    (void)REG_READ(ah,AR_INTR_SYNC_CAUSE(ah));
    if(r->failed||!ath9k_hw_disable(ah)||r->failed)return false;
    // The common reset consumes a latched PCIe completion timeout with BME
    // already clear. Some revisions leave the status latched after reset.
    if(REG_READ(ah,AR_INTR_SYNC_CAUSE(ah))&AR_INTR_SYNC_RADM_CPL_TIMEOUT){
        REG_WRITE(ah,AR_INTR_SYNC_CAUSE_CLR(ah),AR_INTR_SYNC_RADM_CPL_TIMEOUT);
        if(REG_READ(ah,AR_INTR_SYNC_CAUSE(ah))&AR_INTR_SYNC_RADM_CPL_TIMEOUT)return false;
    }
    mask_interrupts(r);
    REG_SET_BIT(ah,AR_DIAG_SW,AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS|AR_DIAG_RX_ABORT|AR_DIAG_RX_DIS);
    if(!dmaIdle(r)||!r->bus.memoryOnly(r->bus.context))return false;
    if(r->nfLoading){
        const u32 agc=REG_READ(ah,AR_PHY_AGC_CONTROL(ah));
        if(r->failed||(agc&AR_PHY_AGC_CONTROL_NF))return false;
        r->nfLoading=false;
    }
    if(r->current)memset(&r->current->calibration,0,sizeof(r->current->calibration));
    return true;
}
/* WoW lowers PHY margin on EDMA. Restore just that bit after wake, even
 * when an interrupted arm falls back to the ordinary suspend path. */
static bool restore_wow_phy(struct AthFamilyHAL *r)
{
    if(!r->wowPhySaved)return true;
    if(r->failed||r->hw.power_mode!=ATH9K_PM_AWAKE||!r->bus.memoryOnly(r->bus.context))return false;
    const u32 value=port_read(&r->hw,AR_PCIE_PHY_REG3);
    if(value==UINT32_MAX)return false;
    const u32 restored=(value&~BIT(13))|(r->wowPhyBit?BIT(13):0);
    if(restored!=value)port_write(&r->hw,restored,AR_PCIE_PHY_REG3);
    if(r->failed)return false;
    r->wowPhySaved=false;
    ++r->wowRestores;
    return true;
}
bool ath_family_wake(struct AthFamilyHAL *r)
{
    if(!r->attached||!r->bus.memoryOnly(r->bus.context))return false;
    r->failed=false;r->failedRegister=0;
    struct ath_hw *ah=&r->hw;
    if(!ath9k_hw_setpower(ah,ATH9K_PM_AWAKE))return false;
    // ASPM may have disappeared during D3. In that case restore the
    // baseline serial word without programming any L1 policy registers.
    if(ah->macKiwiProfile&&!ah->aspm_enabled){
        if(!ath_mac_kiwi_serdes(ah,0)||r->failed)return false;
        udelay(1000);
    }
    if(ah->is_pciexpress)ath9k_hw_configpcipowersave(ah,false);
    if(!restore_wow_phy(r))return false;
    if(r->ar9485||r->ar9565)return ath_family_irq_polling(r);
    return !r->failed;
}
bool ath_family_power_window(struct AthFamilyHAL *r,bool sleep)
{
    if(!r||!r->tuned||r->failed)return false;
    if(sleep&&(!r->transmit||!r->hw.common.curaid||r->nfLoading||r->paprdPending||
       !ath_family_tx_idle(r)||ath_family_rf_killed(r)))return false;
    return ath9k_hw_setpower(&r->hw,sleep?ATH9K_PM_NETWORK_SLEEP:ATH9K_PM_AWAKE)&&!r->failed;
}
bool ath_family_magic_sleep(struct AthFamilyHAL *r)
{
    return ath_family_wow_sleep(r,true,false);
}
bool ath_family_wow_sleep(struct AthFamilyHAL *r,bool magic,bool beaconMiss)
{
    return ath_family_wow_triggers(r,magic,beaconMiss,false);
}
bool ath_family_wow_triggers(struct AthFamilyHAL *r,bool magic,bool beaconMiss,bool disconnect)
{
    return ath_family_wow_patterns(r,magic,beaconMiss,disconnect,false);
}
bool ath_family_wow_patterns(struct AthFamilyHAL *r,bool magic,bool beaconMiss,bool disconnect,bool unicast)
{
    if((!magic&&!beaconMiss&&!disconnect&&!unicast)||!r||r->wowPhySaved)return false;
    if(!r||!r->attached||!r->enhanced||!r->hw.is_pciexpress||!r->hw.common.curaid||
       r->tuned||r->failed||!r->bus.memoryOnly(r->bus.context)||!dmaIdle(r))return false;
    struct ath_hw *ah=&r->hw;
    // Match the two management subtypes and both AP addresses. A one
    // in the hardware mask ignores a byte (including the protected flag).
    // These are wake hints only. No frame is accepted or forwarded.
    if(disconnect||unicast){
        const uint8_t *ap=ah->common.curbssid;
        if((ap[0]&1U)||!(ap[0]|ap[1]|ap[2]|ap[3]|ap[4]|ap[5]))return false;
        u8 pattern[MAX_PATTERN_SIZE]={0},mask[MAX_PATTERN_MASK_SIZE];
        memset(mask,0xff,sizeof(mask));
        ah->wow.max_patterns=(disconnect?2:0)+(unicast?2:0);
        unsigned slot=0;
        if(disconnect){
            mask[0]=0xfe;mask[1]=0x03;mask[2]=0xc0;
            memcpy(pattern+10,ap,6);memcpy(pattern+16,ap,6);
            for(unsigned i=0;i<2;i++){
                pattern[0]=i?0xc0:0xa0;
                if(ath9k_hw_wow_apply_pattern(ah,pattern,mask,slot++,22)||r->failed)return false;
            }
        }
        if(unicast){
            // Match data/QoS data addressed to this STA from this AP.
            // FC byte 1 is masked, so protected data needs no key retention.
            if(!is_valid_ether_addr(ah->common.macaddr))return false;
            mask[0]=0x0e;mask[1]=0;mask[2]=0xff;
            memcpy(pattern+4,ah->common.macaddr,6);memcpy(pattern+10,ap,6);
            for(unsigned i=0;i<2;i++){
                pattern[0]=i?0x88:0x08;
                if(ath9k_hw_wow_apply_pattern(ah,pattern,mask,slot++,16)||r->failed)return false;
            }
        }
    }
    // No key retention, host DMA or keep-alive transmission in suspend.
    const u32 phy=port_read(ah,AR_PCIE_PHY_REG3);
    if(phy==UINT32_MAX)return false;
    r->wowPhyBit=(phy&BIT(13))!=0;
    r->wowPhySaved=true;
    ath9k_hw_wow_enable(ah,((disconnect||unicast)?AH_WOW_USER_PATTERN_EN:0)|(magic?AH_WOW_MAGIC_PATTERN_EN:0)|(beaconMiss?AH_WOW_BEACON_MISS:0));
    const bool armed=!r->failed&&ah->power_mode==ATH9K_PM_NETWORK_SLEEP&&
           (ah->wow.wow_event_mask!=0)&&r->bus.memoryOnly(r->bus.context);
    if(!armed)restore_wow_phy(r);
    return armed;
}
uint32_t ath_family_magic_resume(struct AthFamilyHAL *r)
{
    if(!r||!r->enhanced||!r->bus.memoryOnly(r->bus.context)||r->failed)return UINT32_MAX;
    const u32 result=ath9k_hw_wow_wakeup(&r->hw);
    return r->failed?UINT32_MAX:result;
}
bool ath_family_sleep(struct AthFamilyHAL *r)
{
    if(!r->attached||r->tuned||r->failed||r->nfLoading||!r->bus.memoryOnly(r->bus.context))return false;
    struct ath_hw *ah=&r->hw;
    if(r->wantAWOW&&ah->aspm_enabled&&ah->hw_version.devid==0x002e&&
       ah->is_pciexpress&&ah->power_mode==ATH9K_PM_AWAKE){
        if(!dmaIdle(r))return false;
        if(ath_mac_kiwi_serdes(ah,2)){
            if(r->failed)return false;
            udelay(1000);
            ++r->awowEntries;
        }
    }
    if(ah->is_pciexpress)ath9k_hw_configpcipowersave(ah,true);
    return ath9k_hw_setpower(ah,ATH9K_PM_FULL_SLEEP)&&!r->failed;
}
bool ath_family_configure_msi(struct AthFamilyHAL *r,bool enabled)
{
    if(!r->attached||r->tuned||r->failed||
       (enabled&&(!r->enhanced||!r->hw.is_pciexpress||!r->bus.memoryOnly(r->bus.context))))return false;
    r->hw.msi_enabled=enabled;r->hw.msi_reg=0;
    return true;
}
void ath_family_irq_line(const struct AthFamilyHAL *r,struct AthFamilyIRQLine *line)
{
    const struct ath_hw *ah=&r->hw;
    *line=(struct AthFamilyIRQLine){AR_INTR_ASYNC_CAUSE(ah),AR_INTR_MAC_IRQ,
        AR_INTR_SYNC_CAUSE(ah),AR_INTR_SYNC_DEFAULT};
}
bool ath_family_irq_enable(struct AthFamilyHAL *r,bool sharedLine)
{
    if(!r->tuned||r->failed||(r->ar9485&&sharedLine==r->hw.msi_enabled))return false;
    struct ath_hw *ah=&r->hw;
    ah->imask=ATH9K_INT_GLOBAL|ATH9K_INT_FATAL|ATH9K_INT_TX|ATH9K_INT_RX|ATH9K_INT_RXORN;
    if(AR_SREV_9300_20_OR_LATER(ah))ah->imask|=ATH9K_INT_GTT;
    if(r->ht2GHz||r->ht5GHz)ah->imask|=ATH9K_INT_CST;
    if(r->enhanced)ah->imask|=ATH9K_INT_BB_WATCHDOG;
    if(!r->enhanced)ah->imask|=ATH9K_INT_RXEOL;
    ath9k_hw_set_interrupts(ah);
    atomic_set(&ah->intr_ref_cnt,-1);
    ath9k_hw_enable_interrupts(ah);
    const bool enabled=REG_READ(ah,AR_IER)==AR_IER_ENABLE&&
        (!ah->msi_enabled||(REG_READ(ah,AR_PCIE_MSI(ah))&AR_PCIE_MSI_ENABLE));
    return enabled&&!r->failed;
}
bool ath_family_irq_polling(struct AthFamilyHAL *r)
{
    struct ath_hw *ah=&r->hw;
    ah->imask=0;
    mask_interrupts(r);
    return interrupts_masked(r);
}
struct AthFamilyIRQ ath_family_irq_service(struct AthFamilyHAL *r)
{
    struct AthFamilyIRQ irq={0};
    enum ath9k_int pending=0;
    const bool handled=r->tuned&&!r->failed&&ath9k_hw_getisr(&r->hw,&pending,&irq.syncCause);
    irq.retriedReads=r->irqReadRetries;
    if(!r->tuned||r->failed){irq.flags=AthFamilyIRQFatal|AthFamilyIRQAccess;return irq;}
    if(!handled)return irq;
    irq.flags=AthFamilyIRQHandled;
    irq.pending=pending;
    if(pending&ATH9K_INT_FATAL)irq.flags|=AthFamilyIRQFatal;
    if(pending&ATH9K_INT_BB_WATCHDOG){
        irq.flags|=AthFamilyIRQBaseband;
        irq.watchdog=r->hw.bb_watchdog_last_status;
        // The local AR9003 HAL recognizes 0x1300000a without any PHY
        // writes. Only allow one such event during a passive dwell.
        // Active links, simultaneous faults and unknown signatures fail closed.
        if(r->enhanced&&!r->transmit&&!r->dfsClient&&!irq.syncCause&&
           !(pending&ATH9K_INT_FATAL)&&irq.watchdog==0x1300000a&&!r->passiveBBSeen&&
           !ar9003_hw_bb_watchdog_check(&r->hw))r->passiveBBSeen=true;
        else irq.flags|=AthFamilyIRQFatal;
    }
    if(irq.syncCause&AR_INTR_SYNC_RADM_CPL_TIMEOUT)irq.flags|=AthFamilyIRQCompletionTimeout;
    if(irq.syncCause&AR_INTR_SYNC_HOST1_FATAL)irq.flags|=AthFamilyIRQHostFatal;
    if(irq.syncCause&AR_INTR_SYNC_HOST1_PERR)irq.flags|=AthFamilyIRQParity;
    if(pending&ATH9K_INT_RXORN)irq.flags|=AthFamilyIRQRXOverrun;
    if(pending&ATH9K_INT_RXEOL)irq.flags|=AthFamilyIRQRXEOL;
    if((pending&ATH9K_INT_GTT)&&AR_SREV_9300_20_OR_LATER(&r->hw))
        irq.flags|=AthFamilyIRQTXTimeout|AthFamilyIRQGTT;
    if((pending&ATH9K_INT_CST)&&(r->ht2GHz||r->ht5GHz))
        irq.flags|=AthFamilyIRQTXTimeout|AthFamilyIRQCST;
    return irq;
}

bool ath_family_rx_descriptor(void *storage,uint64_t link,uint64_t data)
{
    if(!storage||(link&&!descriptor32(link))||!dma_span32(data,AthFamilyBufferBytes))return false;
    memset(storage,0,AthFamilyLegacyDescriptorBytes);
    struct ath_desc *d=storage;
    d->ds_link=(uint32_t)link;d->ds_data=(uint32_t)data;d->ds_ctl1=(AthFamilyBufferBytes-4)|AR_RxIntrReq;
    return true;
}
enum AthFamilyResult ath_family_rx_done(uint32_t done)
{
    if(done==UINT32_MAX||poisoned(done))return AthFamilyFault;
    return done&AR_RxDone?AthFamilyComplete:AthFamilyPending;
}

enum AthFamilyResult ath_family_rx_status(struct AthFamilyHAL *r,const void *storage,struct AthFamilyRX *out)
{
    struct ath_rx_status rs={0};
    memset(out,0,sizeof(*out));
    const uint32_t done=r->enhanced?get_unaligned_le32((const u8 *)storage+AthFamilyRxDoneOffset):
        AR5416DESC(storage)->ds_rxstatus8;
    const enum AthFamilyResult progress=ath_family_rx_done(done);
    if(progress!=AthFamilyComplete)return progress;
    const int result=r->enhanced?ath9k_hw_process_rxdesc_edma(&r->hw,&rs,(void *)storage):
        ath9k_hw_rxprocdesc(&r->hw,(struct ath_desc *)storage,&rs);
    if(result)return AthFamilyFault;
    out->timestamp=rs.rs_tstamp;
    out->fastClock=r->current&&IS_CHAN_A_FAST_CLOCK(&r->hw,&r->current->radio);
    out->phyCode=rs.rs_phyerr;out->bytes=rs.rs_datalen;out->more=rs.rs_more;out->rssi=rs.rs_rssi;out->rate=rs.rs_rate;
    out->aggregate=rs.rs_isaggr!=0;out->moreAggregate=rs.rs_moreaggr!=0;
    out->wide=rs.bw==RATE_INFO_BW_40;out->shortGI=(rs.enc_flags&RX_ENC_FLAG_SHORT_GI)!=0;
    const unsigned rawErrors=done&(AR_CRCErr|AR_PHYErr|AR_MichaelErr|AR_DecryptCRCErr|AR_KeyMiss);
    if(rawErrors&AR_CRCErr)out->errors|=AthFamilyRXCRC;
    if(rawErrors&AR_PHYErr)out->errors|=AthFamilyRXPHY;
    if(rawErrors&AR_MichaelErr)out->errors|=AthFamilyRXMIC;
    if(rawErrors&(AR_DecryptCRCErr|AR_KeyMiss))out->errors|=AthFamilyRXDecrypt;
    out->bad=rs.rs_status!=0||!(done&AR_RxFrameOK)||rawErrors;
    if(r->features.antennaActive){
        const bool valid=!out->bad&&!rs.rs_more&&r->hw.common.curaid&&
            rs.rs_rssi_ctl[0]>0&&rs.rs_rssi_ctl[1]>0&&!r->features.wirePriority&&!r->features.btPriority;
        if(!valid)++r->features.antennaSkipped;
        else{
            ++r->features.antennaSamples;
            ath_ant_comb_scan(&r->hw,&r->antenna,&r->features.antennaUpdates,&rs);
            if(r->failed)return AthFamilyFault;
        }
    }
    out->cryptoOnly=(rawErrors&(AR_DecryptCRCErr|AR_KeyMiss))&&
                    !(rawErrors&(AR_CRCErr|AR_PHYErr|AR_MichaelErr));
    out->keyIndex=rs.rs_keyix;
    out->authenticatedCCMP=!out->bad&&(done&AR_RxKeyIdxValid)&&!(done&AR_DecryptBusyErr)&&
        rs.rs_keyix<=FamilyCCMPIndex&&(r->rxKeyMask&(1U<<rs.rs_keyix));
    return AthFamilyComplete;
}

bool ath_family_link_legacy_tail(struct AthFamilyHAL *r,void *tail,uint64_t next)
{
    const struct ar5416_desc *last=tail;
    if(!r||!r->tuned||!r->transmit||r->enhanced||r->failed||!tail||!descriptor32(next)||
       last->ds_link||(last->ds_txstatus9&AR_TxDone)||
       (last->ds_ctl1&(AR_IsAggr|AR_MoreAggr))!=AR_IsAggr)return false;
    ath9k_hw_set_desc_link(&r->hw,tail,(uint32_t)next);
    return last->ds_link==next;
}
bool ath_family_tx_descriptor(struct AthFamilyHAL *r,void *storage,uint64_t data,uint16_t bytes,
                              uint16_t air,const struct AthFamilyTXPlan *plan)
{
    if(!r||!storage||!plan||!r->tuned||!r->transmit||r->failed||!dma_span32(data,bytes)||bytes>4095||
       air<24||air>4095||air>bytes+(plan->hardwareCCMP?12:4)||
       !plan->tries[0]||plan->ac>=r->queues||
       (plan->hardwareCCMP&&(!r->txKeyReady||plan->noAck)))return false;
    const u8 ctsRate=plan->ctsRate;
    const bool band5=IS_CHAN_5GHZ(&r->current->radio);
    const bool legacyCTS=(ctsRate>=0x08&&ctsRate<=0x0f)||(!band5&&ctsRate>=0x18&&ctsRate<=0x1e);
    if(plan->rts&&!plan->ctsSeries)return false;
    if(plan->ctsSeries?(plan->noAck||!legacyCTS):ctsRate!=0)return false;
    const uint8_t aggregate=plan->aggregate;
    if(aggregate>AthFamilyAggregateLast||
       (aggregate&&(plan->noAck||!(plan->rates[0]&0x80U)))||
       ((aggregate==AthFamilyAggregateFirst||aggregate==AthFamilyAggregateMiddle)!=!!plan->nextDescriptor)||
       (plan->nextDescriptor&&!descriptor32(plan->nextDescriptor))||
       (aggregate==AthFamilyAggregateFirst?plan->aggregateLength<=air:plan->aggregateLength!=0))return false;
    struct ath_tx_info info={0};
    info.qcu=plan->ac;info.is_first=info.is_last=true;
    info.aggr=(enum aggr_type)aggregate;
    info.aggr_len=plan->aggregateLength;info.ndelim=plan->delimiters;
    info.link=(uint32_t)plan->nextDescriptor;info.pkt_len=air;
    info.flags=ATH9K_TXDESC_INTREQ|ATH9K_TXDESC_CLRDMASK|
        (plan->noAck?ATH9K_TXDESC_NOACK:0)|(plan->rts?ATH9K_TXDESC_RTSENA:plan->ctsSeries?ATH9K_TXDESC_CTSENA:0);
    if(plan->paprdMask){
        if(!r->paprdPending||r->paprdPending!=plan->paprdMask||!r->enhanced||
           !plan->noAck||plan->hardwareCCMP||aggregate||plan->rates[0]!=0x80||
           plan->tries[0]!=1||plan->tries[1]||plan->tries[2]||plan->tries[3]||bytes!=1800)return false;
        info.flags|=(uint32_t)plan->paprdMask<<ATH9K_TXDESC_PAPRD_S;
    }
    info.rtscts_rate=ctsRate;
    info.buf_addr[0]=(uint32_t)data;info.buf_len[0]=bytes;
    info.type=ATH9K_PKT_TYPE_NORMAL;
    info.keytype=plan->hardwareCCMP?ATH9K_KEY_TYPE_AES:ATH9K_KEY_TYPE_CLEAR;
    info.keyix=plan->hardwareCCMP?FamilyCCMPIndex:ATH9K_TXKEYIX_INVALID;
    info.dur_update=true;
    struct ath_hw *ah=&r->hw;
    if(plan->ldpc){
        if(!r->enhanced||!(ah->caps.hw_caps&ATH9K_HW_CAP_LDPC)||plan->paprdMask||plan->noAck)return false;
        info.flags|=ATH9K_TXDESC_LDPC;
    }
    uint8_t seriesMask=0;
    bool reduced=plan->reduceChains&&ah->macOsprey&&ah->txchainmask==7&&
        !plan->stbcSeries&&!plan->noAck&&!plan->paprdMask&&!r->paprdPending&&
        !ah->config.enable_paprd&&!r->features.paprdActive&&!r->dfsClient&&!r->wantBT;
    for(unsigned i=0;reduced&&i<4;++i)
        if(plan->tries[i]&&(plan->rates[i]<0x80||plan->rates[i]>0x8f))reduced=false;
    for(unsigned i=0;i<4;++i){
        const u8 tries=plan->tries[i],rate=plan->rates[i];
        if(tries>15||(aggregate&&tries&&!(rate&0x80U)))return false;
        if(band5&&tries&&!(rate&0x80U)&&(rate<0x08||rate>0x0f))return false;
        if(tries&&(rate&0x80U)&&(!(r->current->radio.channelFlags&CHANNEL_HT)||rate>0x97U||
           (rate>=0x90U&&(!r->enhanced||(ah->txchainmask&7U)!=7U))||
           (rate>=0x88U&&!(ah->txchainmask&(ah->txchainmask-1U)))))return false;
        if(((plan->wideSeries|plan->sgiSeries)&BIT(i))&&(!tries||!(rate&0x80U)))return false;
        if((plan->wideSeries&BIT(i))&&!(r->current->radio.channelFlags&(CHANNEL_HT40PLUS|CHANNEL_HT40MINUS)))return false;
        if((plan->sgiSeries&BIT(i))&&!(plan->wideSeries&BIT(i))&&!(ah->caps.hw_caps&ATH9K_HW_CAP_SGI_20))return false;
        if(plan->ldpc&&tries&&!(rate&0x80U))return false;
        if(plan->stbcSeries&BIT(i)){
            if(!AR_SREV_9280_20_OR_LATER(ah)||plan->noAck||!tries||rate<0x80||rate>0x87||
               !(ah->txchainmask&(ah->txchainmask-1U)))return false;
            info.rates[i].RateFlags|=ATH9K_RATESERIES_STBC;
        }
        if(tries)seriesMask|=BIT(i);
        info.rates[i].Tries=tries;
        info.rates[i].Rate=rate;info.rates[i].ChSel=reduced?3:ah->txchainmask;
        info.rates[i].PktDuration=plan->duration[i];
        if(plan->ctsSeries&BIT(i))info.rates[i].RateFlags|=ATH9K_RATESERIES_RTS_CTS;
        if(plan->wideSeries&BIT(i))info.rates[i].RateFlags|=ATH9K_RATESERIES_2040;
        if(plan->sgiSeries&BIT(i))info.rates[i].RateFlags|=ATH9K_RATESERIES_HALFGI;
        // Use the hardware rate targets computed from the board CTL and ceiling.
        // TPC is disabled and this field also caps descriptor-specific power.
        info.txpower[i]=min_t(u16,ah->common.regulatory.max_power_level,63);
        const unsigned cap=min_t(unsigned,r->features.powerCeiling,ah->common.regulatory.power_limit);
        if(!cap)return false;
        if(info.txpower[i]>cap)info.txpower[i]=cap;
        r->features.descriptorCeiling=info.txpower[i];
    }
    if((plan->ctsSeries|plan->wideSeries|plan->sgiSeries|plan->stbcSeries)&~seriesMask)return false;
    if(plan->paprdMask){
        if(!ah->paprd_training_power||ah->paprd_training_power>info.txpower[0])return false;
        info.txpower[0]=ah->paprd_training_power;
        info.rates[0].ChSel=plan->paprdMask;
    }
    memset(storage,0,AthFamilyLegacyDescriptorBytes);
    ath9k_hw_set_txdesc(ah,storage,&info);
    if(reduced&&!r->failed&&(plan->aggregate==AthFamilySingle||plan->aggregate==AthFamilyAggregateFirst))++r->chainReductions;
    return !r->failed;
}
bool ath_family_tx_idle(struct AthFamilyHAL *r)
{
    if(!r->tuned||r->failed)return false;
    for(unsigned q=0;q<r->queues;++q)
        if(ath9k_hw_numtxpending(&r->hw,q))return false;
    return !r->failed;
}
bool ath_family_paprd_request(struct AthFamilyHAL *r,bool enable)
{
    if(!r||r->failed||!r->attached||r->tuned)return false;
    struct ath_hw *ah=&r->hw;
    r->wantPAPRD=enable&&(AR_SREV_9300(ah)||AR_SREV_9580(ah))&&r->enhanced&&
        (ah->caps.hw_caps&ATH9K_HW_CAP_PAPRD)&&ah->txchainmask&&
        !(ah->txchainmask&~ah->caps.chip_chainmask)&&!(ah->txchainmask&~7U);
    return true;
}
static void paprd_reject(struct AthFamilyHAL *r)
{
    ++r->features.paprdFailures;
    r->paprdBlocked=true;
    r->paprdPending=0;
    if(!r->failed)ar9003_paprd_enable(&r->hw,false);
}
int ath_family_paprd_next(struct AthFamilyHAL *r)
{
    if(!r->wantPAPRD||r->features.paprdActive||r->paprdBlocked||r->paprdPending||
       !r->transmit||!r->tuned||r->nfLoading)return 0;
    struct ath_hw *ah=&r->hw;
    if(!ar9003_is_paprd_enabled(ah)||!ah->caldata||!ath_family_tx_idle(r)||
       ath_family_rf_killed(r))return r->failed?-1:0;
    if(!r->features.paprdTrained&&!r->paprdRetries&&ar9003_paprd_init_table(ah)<0){
        paprd_reject(r);return r->failed?-1:0;
    }
    if(r->failed)return -1;
    const unsigned missing=ah->txchainmask&~r->features.paprdTrained;
    if(!missing||!ah->paprd_training_power||ah->paprd_training_power>63||
       ah->paprd_training_power>ah->common.regulatory.max_power_level||
       ah->paprd_training_power>ah->common.regulatory.power_limit){
        paprd_reject(r);return r->failed?-1:0;
    }
    const unsigned chain=__builtin_ctz(missing);
    if(!ar9003_paprd_setup_gain_table(ah,chain)){paprd_reject(r);return r->failed?-1:0;}
    if(r->failed)return -1;
    r->paprdPending=BIT(chain);
    return r->paprdPending;
}
bool ath_family_paprd_finish(struct AthFamilyHAL *r,uint8_t mask,bool success)
{
    struct ath_hw *ah=&r->hw;
    if(!mask||mask!=r->paprdPending||!r->tuned||!ah->caldata||r->failed)return false;
    r->paprdPending=0;
    const int rc=success&&ar9003_paprd_is_done(ah)?
        ar9003_paprd_create_curve(ah,ah->caldata,__builtin_ctz(mask)):-EIO;
    if(rc==-EINPROGRESS&&++r->paprdRetries<=2)return !r->failed;
    if(rc||r->failed){paprd_reject(r);return !r->failed;}
    r->paprdRetries=0;
    r->features.paprdTrained|=mask;
    if(r->features.paprdTrained==ah->txchainmask){
        ar9003_paprd_enable(ah,false);
        for(int i=0;i<3&&!r->failed;++i)
            if(ah->txchainmask&BIT(i))ar9003_paprd_populate_single_table(ah,ah->caldata,i);
        if(r->failed)return false;
        set_bit(PAPRD_DONE,&ah->caldata->cal_flags);
        ar9003_paprd_enable(ah,true);
        r->features.paprdActive=ah->paprd_table_write_done&&!r->failed;
        if(!r->features.paprdActive)paprd_reject(r);
    }
    return !r->failed;
}
static bool write_ccmp_key(struct ath_hw *ah,unsigned index,const uint8_t *key,const uint8_t *mac)
{
    const u32 base=AR_KEYTABLE_KEY0(index);
    // Invalidate the MAC match before writing the paired key registers.
    REG_WRITE(ah,base+24,0);
    REG_WRITE(ah,base+28,0);
    REG_WRITE(ah,base,key?get_unaligned_le32(key):0);
    REG_WRITE(ah,base+4,key?get_unaligned_le16(key+4):0);
    REG_WRITE(ah,base+8,key?get_unaligned_le32(key+6):0);
    REG_WRITE(ah,base+12,key?get_unaligned_le16(key+10):0);
    REG_WRITE(ah,base+16,key?get_unaligned_le32(key+12):0);
    const u32 type=key?AR_KEYTABLE_TYPE_CCM:AR_KEYTABLE_TYPE_CLR;
    REG_WRITE(ah,base+20,type);
    const u32 low=mac?get_unaligned_le32(mac):0;
    const u32 high=mac?get_unaligned_le16(mac+4):0;
    const u32 mac0=(low>>1)|(high<<31);
    const u32 mac1=(high>>1)|(key?AR_KEYTABLE_VALID:0);
    REG_WRITE(ah,base+24,mac0);
    REG_WRITE(ah,base+28,mac1);
    return REG_READ(ah,base+28)==mac1&&REG_READ(ah,base+24)==mac0&&
        (REG_READ(ah,base+20)&7U)==type&&!radio(ah)->failed;
}
bool ath_family_ccmp_tx(struct AthFamilyHAL *r,const uint8_t *key,const uint8_t *bssid)
{
    if(!key&&!r->txKeyDirty&&!r->rxKeyDirty)return true;
    if(!(r->hw.common.crypt_caps&ATH_CRYPT_CAP_CIPHER_AESCCM)||r->failed||(key&&(!bssid||!is_valid_ether_addr(bssid)))||
       (!r->bus.memoryOnly(r->bus.context)&&!ath_family_tx_idle(r))||
       (r->rxKeyDirty&&(key||!r->bus.memoryOnly(r->bus.context)))||
       (key&&(!r->tuned||!r->transmit)))return false;
    struct ath_hw *ah=&r->hw;
    r->txKeyReady=false;r->txKeyDirty=true;r->rxKeyMask=0;
    REG_SET_BIT(ah,AR_DIAG_SW,AR_DIAG_ENCRYPT_DIS|AR_DIAG_DECRYPT_DIS);
    if(r->rxKeyDirty){
        for(unsigned i=0;i<FamilyCCMPIndex;++i)
            if(!write_ccmp_key(ah,i,NULL,NULL))return false;
        r->rxKeyDirty=false;
    }
    if(!write_ccmp_key(ah,FamilyCCMPIndex,key,bssid))return false;
    if(!key){r->txKeyDirty=false;return !r->failed;}
    REG_CLR_BIT(ah,AR_DIAG_SW,AR_DIAG_ENCRYPT_DIS);
    const u32 gate=REG_READ(ah,AR_DIAG_SW);
    r->txKeyReady=!r->failed&&(gate&(AR_DIAG_ENCRYPT_DIS|AR_DIAG_DECRYPT_DIS))==AR_DIAG_DECRYPT_DIS;
    return r->txKeyReady;
}
bool ath_family_pause_rx_keys(struct AthFamilyHAL *r)
{
    if(!r->ccmpRX||!r->tuned||r->failed||r->nfLoading||!ath_family_tx_idle(r))return false;
    struct ath_hw *ah=&r->hw;
    mask_interrupts(r);
    REG_SET_BIT(ah,AR_DIAG_SW,AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS);
    ath9k_hw_setrxfilter(ah,0);
    const bool pcu=ath9k_hw_setrxabort(ah,true);
    bool needsReset=false;
    const bool rx=ath9k_hw_stopdmarecv(ah,&needsReset);
    return pcu&&rx&&!needsReset&&dmaIdle(r);
}
bool ath_family_ccmp_rx(struct AthFamilyHAL *r,const uint8_t *const keys[5],const uint8_t bssid[6],bool tx)
{
    if(!r->ccmpRX||r->failed||!r->tuned||!r->transmit||!keys||!bssid||
       !is_valid_ether_addr(bssid)||!r->bus.memoryOnly(r->bus.context)||!dmaIdle(r))return false;
    struct ath_hw *ah=&r->hw;
    const u32 gates=AR_DIAG_ENCRYPT_DIS|AR_DIAG_DECRYPT_DIS;
    r->txKeyReady=false;r->txKeyDirty=r->rxKeyDirty=true;r->rxKeyMask=0;
    REG_SET_BIT(ah,AR_DIAG_SW,gates);
    uint8_t mask=0;
    for(unsigned i=0;i<=FamilyCCMPIndex;++i){
        if(!write_ccmp_key(ah,i,keys[i],keys[i]&&i==FamilyCCMPIndex?bssid:NULL))return false;
        if(keys[i])mask|=1U<<i;
    }
    const u32 policy=(mask?0:AR_DIAG_DECRYPT_DIS)|(tx&&keys[FamilyCCMPIndex]?0:AR_DIAG_ENCRYPT_DIS);
    REG_RMW(ah,AR_DIAG_SW,policy,gates&~policy);
    if((REG_READ(ah,AR_DIAG_SW)&gates)!=policy||r->failed)return false;
    r->rxKeyMask=mask;r->rxKeyDirty=mask!=0;
    r->txKeyDirty=keys[FamilyCCMPIndex]!=NULL;
    r->txKeyReady=tx&&r->txKeyDirty;
    return true;
}
void ath_family_cache_home_calibration(struct AthFamilyHAL *r,bool save)
{
    if(save&&r->tuned&&!r->failed&&r->hw.caldata==&r->current->calibration){
        r->homeFrequency=r->current->radio.channel;r->homeFlags=r->current->radio.channelFlags;
        r->homeCalibration=r->current->calibration;
    }else r->homeFrequency=r->homeFlags=0;
}
bool ath_family_tx_quiet(struct AthFamilyHAL *r)
{
    if(!r->tuned||r->failed)return false;
    r->dfsAuthorized=false;
    const u32 inhibit=AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS;
    REG_SET_BIT(&r->hw,AR_DIAG_SW,inhibit);
    ath9k_hw_abort_tx_dma(&r->hw);
    return (REG_READ(&r->hw,AR_DIAG_SW)&inhibit)==inhibit&&ath_family_tx_idle(r);
}
bool ath_family_tx_edca(struct AthFamilyHAL *r,const struct AthFamilyEDCA *parameters)
{
    if(!ath_family_tx_idle(r))return false;
    for(unsigned q=0;q<r->queues;++q){
        const struct AthFamilyEDCA *ac=&parameters[q];
        if(!ac->aifs||ac->aifs>15||ac->cwMin>ac->cwMax||ac->cwMax>1023||
           ((ac->cwMin+1)&ac->cwMin)||((ac->cwMax+1)&ac->cwMax))return false;
    }
    for(unsigned q=0;q<r->queues;++q){
        const struct AthFamilyEDCA *ac=&parameters[q];
        struct ath9k_tx_queue_info *qi=&r->hw.txq[q];
        qi->tqi_cwmin=ac->cwMin;qi->tqi_cwmax=ac->cwMax;qi->tqi_aifs=ac->aifs;
        qi->tqi_burstTime=min_t(u32,(u32)ac->txop*32U,AR_D_CHNTIME_DUR);
        if(!ath9k_hw_resettxqueue(&r->hw,q)||r->failed)return false;
    }
    return !r->failed;
}
bool ath_family_tx_start(struct AthFamilyHAL *r,uint8_t ac,uint64_t desc)
{
    if(!r||!descriptor32(desc)||(r->dfsClient&&(!r->dfsAuthorized||r->survey!=AthSurveyRadar))||
       !r->tuned||r->failed||!r->transmit||ac>=r->queues||
       ath_family_rf_killed(r)||(!r->enhanced&&(ath9k_hw_numtxpending(&r->hw,ac)||r->failed)))return false;
    // Each EDMA TXDP write queues one independent chain. Only the legacy
    // DMA path needs TXE, which restarts the queue from its current TXDP.
    ath9k_hw_puttxbuf(&r->hw,ac,(uint32_t)desc);
    if(!r->enhanced)ath9k_hw_txstart(&r->hw,ac);
    return !r->failed;
}
bool ath_family_queue_clock(struct AthFamilyHAL *r,uint32_t *clock,uint32_t *obs)
{
    if(!r||!clock||!obs||!r->tuned||r->failed||r->hw.power_mode!=ATH9K_PM_AWAKE)return false;
    const u32 tsf=port_read(&r->hw,AR_TSF_L32);
    if(tsf==UINT32_MAX)return false;
    const u32 observation=port_read(&r->hw,AR_OBS_BUS_1);
    if(observation==UINT32_MAX)return false;
    *clock=tsf;*obs=observation;
    return true;
}
/* Only sample a stuck, awake queue. No TXDP, no status with read-to-clear
 * semantics, and no partially populated output on bus loss. */
bool ath_family_queue_snapshot(struct AthFamilyHAL *r,uint8_t ac,struct AthFamilyQueueSnapshot *out)
{
    if(!r||!out||ac>=r->queues||ac>=4||!r->tuned||r->failed||
       r->hw.power_mode!=ATH9K_PM_AWAKE)return false;
    const u32 registers[]={AR_QSTS(ac),AR_Q_TXE,AR_Q_TXD,AR_QCBRCFG(ac),AR_QMISC(ac),
                           AR_QRDYTIMECFG(ac),AR_Q_RDYTIMESHDN,AR_OBS_BUS_1,AR_TSF_L32};
    u32 sample[ARRAY_SIZE(registers)];
    for(unsigned i=0;i<ARRAY_SIZE(registers);++i){
        sample[i]=port_read(&r->hw,registers[i]);
        if(sample[i]==UINT32_MAX||r->failed)return false;
    }
    *out=(struct AthFamilyQueueSnapshot){sample[0],sample[1]&15U,sample[2]&15U,sample[3],
        sample[4],sample[5],sample[6]&15U,sample[7],sample[8]};
    return true;
}
bool ath_family_legacy_tx_queue(struct AthFamilyHAL *r,uint8_t ac,struct AthFamilyTXQueueState *out)
{
    if(!r||!out||!r->tuned||r->failed||r->enhanced||ac>=r->queues)return false;
    struct ath_hw *ah=&r->hw;
    const u32 status=REG_READ(ah,AR_QSTS(ac));
    if(status==UINT32_MAX)return false;
    const u32 enabled=REG_READ(ah,AR_Q_TXE);
    if(enabled==UINT32_MAX)return false;
    const u32 pointer=REG_READ(ah,AR_QTXDP(ac));
    if(r->failed||pointer==UINT32_MAX)return false;
    out->pending=status&AR_Q_STS_PEND_FR_CNT;
    out->enabled=(enabled&BIT(ac))!=0;
    out->pointer=pointer;
    return true;
}
static enum AthFamilyResult tx_status_fault(const char **reason,const char *detail)
{
    if(reason)*reason=detail;
    return AthFamilyFault;
}
unsigned ath_family_legacy_tx_series(uint32_t done)
{
    return MS(done,AR_FinalTxIdx);
}
enum AthFamilyResult ath_family_tx_done(struct AthFamilyHAL *r,uint32_t done,const char **reason)
{
    if(reason)*reason=NULL;
    if(!r->tuned||r->failed)return tx_status_fault(reason,"hal-unavailable");
    if(done==UINT32_MAX||poisoned(done))return tx_status_fault(reason,"invalid-done-word");
    return done&AR_TxDone?AthFamilyComplete:AthFamilyPending;
}
enum AthFamilyResult ath_family_tx_peek(struct AthFamilyHAL *r,const void *storage,uint8_t *ac,const char **reason)
{
    const uint32_t done=r->enhanced?get_unaligned_le32((const u8 *)storage+AthFamilyTxDoneOffset):
                                    AR5416DESC(storage)->ds_txstatus9;
    const enum AthFamilyResult progress=ath_family_tx_done(r,done,reason);
    if(progress!=AthFamilyComplete)return progress;
    if(r->enhanced){
        const uint32_t type=((const struct ar9003_txs *)storage)->ds_info;
        *ac=MS(type,AR_TxQcuNum);
        if(MS(type,AR_DescId)!=ATHEROS_VENDOR_ID)return tx_status_fault(reason,"invalid-vendor");
        if(!(type&AR_TxRxDesc)||(type&AR_CtrlStat))return tx_status_fault(reason,"invalid-record-type");
        if(*ac>=r->queues)return tx_status_fault(reason,"invalid-queue-id");
    }else{
        // Legacy completion lives in the last descriptor of the selected QCU.
        if(*ac>=r->queues)return tx_status_fault(reason,"invalid-queue-id");
        const u32 pending=ath9k_hw_numtxpending(&r->hw,*ac);
        if(r->failed)return AthFamilyFault;
        if(pending)return AthFamilyPending;
    }
    return AthFamilyComplete;
}
enum AthFamilyResult ath_family_tx_complete(struct AthFamilyHAL *r,const void *storage,
                                             const struct AthFamilyTXPlan *plan,struct AthFamilyTX *out)
{
    memset(out,0,sizeof(*out));
    uint8_t ac=plan->ac;
    const enum AthFamilyResult progress=ath_family_tx_peek(r,storage,&ac,NULL);
    if(progress!=AthFamilyComplete)return progress;
    if(ac!=plan->ac)return AthFamilyFault;
    if(r->enhanced){
        const struct ar9003_txs *s=storage;
        const u32 status=s->status3;
        if(status&AR_Filtered)out->errors|=AthFamilyTXFiltered;
        if(status&AR_DescCfgErr)out->errors|=AthFamilyTXDescriptor;
        if(status&AR_TxTimerExpired)out->errors|=AthFamilyTXExpired;
        if(s->status8&AR_TxOpExceeded)out->errors|=AthFamilyTXLimit;
        if(status&(AR_FIFOUnderrun|AR_TxDataUnderrun|AR_TxDelimUnderrun)){
            out->errors|=AthFamilyTXUnderrun;
            ath9k_hw_updatetxtriglevel(&r->hw,true);
        }
        if(status&AR_ExcessiveRetries)out->errors|=AthFamilyTXNoACK;
        out->acked=(status&AR_FrmXmitOK)&&!out->errors;
        out->timestamp=s->status4;
        out->finalSeries=MS(s->status8,AR_FinalTxIdx);
        out->retries=MS(s->status3,AR_DataFailCnt);
        out->blockAck=(s->status2&AR_TxBaStatus)!=0;
        out->baTID=MS(s->status8,AR_TxTid);
        out->baSequence=MS(s->status8,AR_SeqNum);
        out->baBitmap=(uint64_t)s->status5|((uint64_t)s->status6<<32);
    }else{
        struct ath_tx_status tx={0};
        if(ath9k_hw_txprocdesc(&r->hw,(void *)storage,&tx))return AthFamilyFault;
        out->acked=tx.ts_status==ATH9K_TX_ACKED&&!(tx.ts_flags&
            (ATH9K_TX_DESC_CFG_ERR|ATH9K_TX_DATA_UNDERRUN|ATH9K_TX_DELIM_UNDERRUN));
        if(tx.ts_status&ATH9K_TXERR_FILT)out->errors|=AthFamilyTXFiltered;
        if(tx.ts_status&ATH9K_TXERR_XTXOP)out->errors|=AthFamilyTXLimit;
        if(tx.ts_status&ATH9K_TXERR_TIMER_EXPIRED)out->errors|=AthFamilyTXExpired;
        if(tx.ts_status&ATH9K_TXERR_XRETRY)out->errors|=AthFamilyTXNoACK;
        if(tx.ts_flags&ATH9K_TX_DESC_CFG_ERR)out->errors|=AthFamilyTXDescriptor;
        if((tx.ts_status&ATH9K_TXERR_FIFO)||(tx.ts_flags&(ATH9K_TX_DATA_UNDERRUN|ATH9K_TX_DELIM_UNDERRUN)))
            out->errors|=AthFamilyTXUnderrun;
        out->timestamp=tx.ts_tstamp;
        out->finalSeries=tx.ts_rateindex;
        out->retries=tx.ts_longretry;
        out->blockAck=(tx.ts_flags&ATH9K_TX_BA)!=0;
        out->baTID=tx.tid;
        out->baSequence=tx.ts_seqnum;
        out->baBitmap=(uint64_t)tx.ba_low|((uint64_t)tx.ba_high<<32);
    }
    // Preserve explicit XRETRY before normalizing ambiguous no-ACK status.
    out->exhausted=(out->errors&AthFamilyTXNoACK)!=0;
    if(!out->acked&&!out->errors&&!plan->noAck)out->errors=AthFamilyTXNoACK;
    return r->failed||out->finalSeries>=4||!plan->tries[out->finalSeries]?AthFamilyFault:AthFamilyComplete;
}
static int calibrate(struct AthFamilyHAL *r,bool longcal)
{
    if(!r->tuned||r->failed)return -EIO;
    struct ath_hw *ah=&r->hw;
    const int result=ath9k_hw_calibrate(ah,&r->current->radio,ah->rxchainmask,longcal);
    if(r->failed)return -EIO;
    if(result<=0||!ah->cal_list)return result;
    // A legacy periodic calibration can time out and leave CAL_WAITING.
    // Check the actual completion bits for this channel before letting TX run.
    struct ath9k_cal_list *entry=ah->cal_list;
    do {
        if(!(r->current->calibration.CalValid&entry->calData->calType))return 0;
        entry=entry->calNext;
    } while(entry!=ah->cal_list);
    return result;
}
int ath_family_calibrate(struct AthFamilyHAL *r,bool longcal)
{
    // No generic periodic pass may consume a deferred initial measurement.
    if(r->hw.mac9287WaitForRX)return r->failed||!r->tuned?-EIO:0;
    return calibrate(r,longcal);
}

// These particular PHY registers and measured powers cannot be all ones.
// Preserve the offending address for the post-stop snapshot.
static u32 read9287Calibration(struct AthFamilyHAL *r,u32 reg)
{
    const u32 value=REG_READ(&r->hw,reg);
    if(value==UINT32_MAX)failed(r,reg);
    return value;
}

// The dedicated AR9287 owner restarts NF in update mode after EVERY
// filtered load, including the last. A load alone clears ENABLE_NF.
// Start and collect on separate timer passes. Do not start another load
// for this last sample or race a running IQ/ADC measurement.
static int refresh9287NF(struct AthFamilyHAL *r,struct AthFamily9287Calibration *s,uint64_t now)
{
    struct ath_hw *ah=&r->hw;
    if(r->nfLoading||s->nfRefreshing||ah->cal_list_curr->calState!=CAL_WAITING||
       (s->timing&AR_PHY_TIMING_CTRL4_DO_CAL)||(s->agc&AR_PHY_AGC_CONTROL_NF)||
       test_bit(NFCAL_PENDING,&ah->caldata->cal_flags))return -EIO;
    s->stage="nf-refresh";
    s->stepStarted=now;
    ath9k_hw_start_nfcal(ah,true);
    if(r->failed)return -EIO;
    s->nfRefreshing=true;
    return 0;
}

static int start9287Sample(struct AthFamilyHAL *r,struct AthFamily9287Calibration *s,uint64_t now)
{
    struct ath_hw *ah=&r->hw;
    struct ath9k_cal_list *entry=ah->cal_list_curr;
    if(!entry||entry->calState!=CAL_WAITING||s->nfRefreshing||!s->nfRefreshes)return -EINVAL;
    s->triggerAGC=s->agc;
    s->rxMask=read9287Calibration(r,AR_PHY_RX_CHAINMASK);
    s->calMask=read9287Calibration(r,AR_PHY_CAL_CHAINMASK);
    if(r->failed)return -EIO;
    if((s->rxMask&7U)!=ah->rxchainmask||(s->calMask&7U)!=ah->rxchainmask){
        s->stage="chain-mask";return -EIO;
    }
    if(entry==&ah->iq_caldata){s->stage="iq";++s->iqStarts;}
    else if(entry==&ah->adcdc_caldata){s->stage="adc-dc";++s->adcStarts;}
    else return -EINVAL;
    ath9k_hw_reset_calibration(ah,entry);
    s->stepStarted=now;
    return r->failed?-EIO:0;
}

static int retry9287Sample(struct AthFamilyHAL *r,struct AthFamily9287Calibration *s,uint64_t now,bool invalid)
{
    struct ath_hw *ah=&r->hw;
    // Preserve an already validated ADC result when only IQ needs retry.
    // Do not issue another trigger if the previous one could not be stopped.
    if(s->timing&AR_PHY_TIMING_CTRL4_DO_CAL){
        if(!s->timeouts++){
            s->firstTimeoutTiming=s->timing;
            s->firstTimeoutAGC=s->agc;
        }
        REG_CLR_BIT(ah,AR_PHY_TIMING_CTRL4(0),AR_PHY_TIMING_CTRL4_DO_CAL);
        if((read9287Calibration(r,AR_PHY_TIMING_CTRL4(0))&AR_PHY_TIMING_CTRL4_DO_CAL)||r->failed){
            s->stage="trigger-stop";return -EIO;
        }
    }
    if(invalid)++s->invalidIQ;
    if(s->retries||s->elapsed>=AthFamily9287InitialMaxMs)return invalid?-EINVAL:-ETIMEDOUT;
    ++s->retries;
    ah->cal_list_curr->calState=CAL_WAITING;
    // Match the dedicated owner's five-second pause. No sleep on the
    // workloop. The old RX evidence must not authorize the next trigger.
    s->stage="retry-wait";
    s->retryPending=true;
    s->retryRXBase=s->rxFrames;
    s->stepStarted=now;
    return 0;
}

// AR9287 station acquisition. This runs only on the timer, never in an
// interrupt. Each pass advances at most one measurement or one NF load.
static int advance9287(struct AthFamilyHAL *r,struct AthFamily9287Calibration *s,uint64_t now)
{
    if(!r||!s||!r->tuned||!r->current||r->failed||!r->hw.mac9287WaitForRX||
       !AR_SREV_9287(&r->hw)||r->transmit!=s->iqDeferred||now<s->started||now<s->stepStarted)return -EIO;
    struct ath_hw *ah=&r->hw;
    struct ath9k_cal_list *entry=ah->cal_list_curr;
    if(!entry||ah->caldata!=&r->current->calibration||ah->curchan!=&r->current->radio)return -EINVAL;
    s->elapsed=(uint32_t)(now-s->started);
    s->agc=REG_READ(ah,AR_PHY_AGC_CONTROL(ah));
    s->timing=read9287Calibration(r,AR_PHY_TIMING_CTRL4(0));
    s->mode=read9287Calibration(r,AR_PHY_CALMODE);
    s->phy=read9287Calibration(r,AR_PHY_ACTIVE);
    s->diag=read9287Calibration(r,AR_DIAG_SW);
    if(r->failed)return -EIO;
    const u32 guards=AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS;
    if((s->diag&guards)!=(s->iqDeferred?0U:guards))return -EIO;
    if(s->iqDeferred&&(entry!=&ah->iq_caldata||entry->calState!=CAL_RUNNING||
       IS_CHAN_HT40(ah->curchan)||s->mode!=AR_PHY_CALMODE_IQ||
       !(s->phy&AR_PHY_ACTIVE_EN)||(s->diag&(AR_DIAG_RX_DIS|AR_DIAG_RX_ABORT))))return -EIO;

    if(s->retryPending){
        if(s->timing&AR_PHY_TIMING_CTRL4_DO_CAL){s->stage="stale-trigger";return -EIO;}
        if(now-s->stepStarted<5000)return 0;
        if(s->rxFrames==s->retryRXBase){
            s->stage="retry-rx";
            return now-s->stepStarted>=10000?-ETIMEDOUT:0;
        }
        s->retryPending=false;
        return refresh9287NF(r,s,now);
    }
    if(s->nfRefreshing){
        if(s->agc&AR_PHY_AGC_CONTROL_NF)return now-s->stepStarted>=2000?-ETIMEDOUT:0;
        if(!test_bit(NFCAL_PENDING,&ah->caldata->cal_flags)||
           !ath9k_hw_getnf(ah,ah->curchan)||r->failed)return -EIO;
        s->nfRefreshing=false;
        ++s->nfRefreshes;
    }
    if(r->nfLoading){
        s->stage="nf-load";
        if(s->agc&AR_PHY_AGC_CONTROL_NF)return now-s->stepStarted>=2000?-ETIMEDOUT:0;
        ath9k_hw_loadnf_finish(ah,ah->curchan);
        if(r->failed)return -EIO;
        r->nfLoading=false;
        if(s->nfSamples==AR_PHY_CCA_FILTERWINDOW_LENGTH)
            return refresh9287NF(r,s,now);
        ath9k_hw_start_nfcal(ah,true);
        s->stage="nf-measure";
        return r->failed?-EIO:0;
    }
    if(s->nfSamples<AR_PHY_CCA_FILTERWINDOW_LENGTH){
        s->stage="nf-measure";
        if(s->agc&AR_PHY_AGC_CONTROL_NF)return s->elapsed>=10000?-ETIMEDOUT:0;
        if(!ath9k_hw_getnf(ah,ah->curchan)||r->failed)return -EIO;
        ++s->nfSamples;
        r->nfLoading=true;
        s->stage="nf-load";s->stepStarted=now;
        (void)ath9k_hw_loadnf_begin(ah,ah->curchan);
        return r->failed?-EIO:0;
    }
    if((s->agc&AR_PHY_AGC_CONTROL_NF)||test_bit(NFCAL_PENDING,&ah->caldata->cal_flags)){
        s->stage="nf-busy";
        return s->elapsed>=10000?-ETIMEDOUT:0;
    }
    if(!s->rxSeen||!(s->phy&AR_PHY_ACTIVE_EN)||(s->diag&(AR_DIAG_RX_DIS|AR_DIAG_RX_ABORT))){
        s->stage=s->rxSeen?"rx-disabled":"waiting-rx";
        return s->elapsed>=10000?-ETIMEDOUT:0;
    }
    if(entry->calState==CAL_WAITING){
        if(s->timing&AR_PHY_TIMING_CTRL4_DO_CAL){
            s->stage="stale-trigger";
            return -EIO;
        }
        return start9287Sample(r,s,now);
    }
    if(entry->calState!=CAL_RUNNING)return -EINVAL;
    // Observe completion before checking elapsed time. The workloop may
    // run late. Never start a long NF calibration while IQ/ADC owns DO_CAL.
    if(s->timing&AR_PHY_TIMING_CTRL4_DO_CAL){
        const uint64_t age=now-s->stepStarted;
        // On 20 MHz a running RX IQ measurement can finish during
        // association. Only admit the selected AP after a fresh beacon
        // during this trigger. Never release a failed/invalid sample.
        if(!s->iqDeferred&&age>=1500&&age<30000&&entry==&ah->iq_caldata&&
           !IS_CHAN_HT40(ah->curchan)&&s->mode==AR_PHY_CALMODE_IQ&&
           !(s->timing&AR_PHY_TIMING_CTRL4_IQCORR_ENABLE)&&
           s->nfRefreshes&&!s->retries&&!s->invalidIQ&&s->iqStarts==1&&
           s->targetBeaconMs>s->stepStarted&&now>=s->targetBeaconMs&&now-s->targetBeaconMs<=500){
            s->rxMask=read9287Calibration(r,AR_PHY_RX_CHAINMASK);
            s->calMask=read9287Calibration(r,AR_PHY_CAL_CHAINMASK);
            if(r->failed||!ah->rxchainmask||(s->rxMask&7U)!=ah->rxchainmask||
               (s->calMask&7U)!=ah->rxchainmask||!ah->common.regulatory.max_power_level||
               ath_family_rf_killed(r)||r->failed){s->stage="iq-guard";return -EIO;}
            s->stage="iq-pending";
            r->transmit=s->iqDeferred=true;
        }
        if(age<30000)return 0;
        if(!s->iqDeferred)return retry9287Sample(r,s,now,false);
        // A verified stop leaves the IQ entry inactive until a fresh
        // reset. Keep NF and temperature maintenance, never set CalValid.
        s->firstTimeoutTiming=s->timing;s->firstTimeoutAGC=s->agc;++s->timeouts;
        REG_CLR_BIT(ah,AR_PHY_TIMING_CTRL4(0),AR_PHY_TIMING_CTRL4_DO_CAL);
        s->timing=read9287Calibration(r,AR_PHY_TIMING_CTRL4(0));
        if(r->failed||(s->timing&(AR_PHY_TIMING_CTRL4_DO_CAL|AR_PHY_TIMING_CTRL4_IQCORR_ENABLE))){
            s->stage="trigger-stop";return -EIO;
        }
        entry->calState=CAL_INACTIVE;
        ah->mac9287WaitForRX=false;
        s->stage="iq-stopped";
        s->iqParked=true;
        return 0;
    }
    if(entry==&ah->iq_caldata){
        // Linux skips an unusable chain in the IQ postprocessor but still
        // sets CalValid. Require usable denominators on both active chains.
        for(unsigned i=0;i<2;++i)if(ah->rxchainmask&BIT(i)){
            const u32 pi=read9287Calibration(r,AR_PHY_CAL_MEAS_0(i));
            const u32 pq=read9287Calibration(r,AR_PHY_CAL_MEAS_1(i));
            if(r->failed)return -EIO;
            if(!pi||pq<64||(pi/2+pq/2)<128){
                if(s->iqDeferred){++s->invalidIQ;s->stage="iq-invalid";return -EINVAL;}
                return retry9287Sample(r,s,now,true);
            }
        }
    }
    const int result=calibrate(r,false);
    s->valid=ah->caldata->CalValid;
    if(result<0)return result;
    if(!result){
        // The Linux collector starts IQ automatically after HT40 ADC DC.
        if(ah->cal_list_curr!=entry){
            if(ah->cal_list_curr!=&ah->iq_caldata||ah->cal_list_curr->calState!=CAL_RUNNING)return -EINVAL;
            s->triggerAGC=s->agc;
            s->stage="iq";s->stepStarted=now;++s->iqStarts;
        }
        return 0;
    }
    if(ah->iq_caldata.calState!=CAL_DONE||!s->iqStarts||
       (IS_CHAN_HT40(ah->curchan)&&ah->adcdc_caldata.calState!=CAL_DONE))return -EINVAL;
    s->timing=read9287Calibration(r,AR_PHY_TIMING_CTRL4(0));
    if(r->failed||(s->timing&AR_PHY_TIMING_CTRL4_DO_CAL)||
       !(s->timing&AR_PHY_TIMING_CTRL4_IQCORR_ENABLE))return -EIO;
    ah->mac9287WaitForRX=false;
    // The station owner still checks RF kill, enables ACK and handles auth.
    r->transmit=true;
    s->iqDeferred=false;
    s->stage="complete";
    return 1;
}
int ath_family_9287_initial_step(struct AthFamilyHAL *r,struct AthFamily9287Calibration *s,uint64_t now)
{
    const int result=advance9287(r,s,now);
    // Consume completion first, even if the last timer fired late.
    if(!result&&s->elapsed>=AthFamily9287InitialMaxMs)return -ETIMEDOUT;
    return result;
}

// AR9287 HT20 only. Keep the previously validated correction in hardware
// during the measurement. Do not let the generic longcal start NF over IQ.
int ath_family_9287_refresh(struct AthFamilyHAL *r,struct AthFamilyIQRefresh *q,uint64_t now)
{
    enum { Begin, RefreshNF, Sample, Backoff };
    const u32 coefficients=AR_PHY_TIMING_CTRL4_IQCORR_Q_I_COFF|
        AR_PHY_TIMING_CTRL4_IQCORR_Q_Q_COFF|AR_PHY_TIMING_CTRL4_IQCORR_ENABLE;
    if(!r||!q||!r->tuned||r->failed||!r->current||!r->transmit||r->nfLoading||
       !AR_SREV_9287(&r->hw)||now<q->since)return -EIO;
    struct ath_hw *ah=&r->hw;
    struct ath9k_cal_list *iq=&ah->iq_caldata;
    if(!ah->caldata||ah->caldata!=&r->current->calibration||ah->curchan!=&r->current->radio||
       IS_CHAN_HT40(ah->curchan)||ah->mac9287WaitForRX||ah->cal_list_curr!=iq||
       iq->calNext!=iq||!iq->calData||iq->calData->calNumSamples!=1||
       !(ah->caldata->CalValid&iq->calData->calType)||
       iq->calState!=(q->phase==Sample?CAL_RUNNING:CAL_DONE))return -EINVAL;
    const u32 timing=read9287Calibration(r,AR_PHY_TIMING_CTRL4(0));
    const u32 agc=read9287Calibration(r,AR_PHY_AGC_CONTROL(ah));
    const u32 rx=read9287Calibration(r,AR_PHY_RX_CHAINMASK)&7U;
    const u32 mask=read9287Calibration(r,AR_PHY_CAL_CHAINMASK)&7U;
    const u32 diag=read9287Calibration(r,AR_DIAG_SW);
    if(!rx||rx>3||rx!=ah->rxchainmask||mask!=rx||(q->phase&&rx!=q->mask)||
       !(timing&AR_PHY_TIMING_CTRL4_IQCORR_ENABLE)||(diag&(AR_DIAG_RX_DIS|AR_DIAG_RX_ABORT))||
       !(read9287Calibration(r,AR_PHY_ACTIVE)&AR_PHY_ACTIVE_EN)||r->failed)return -EIO;
    q->mask=rx;
    for(unsigned i=0;i<2;i++)if(rx&BIT(i)){
        const u32 value=(i?read9287Calibration(r,AR_PHY_TIMING_CTRL4(i)):timing)&coefficients;
        if(r->failed||(q->phase&&q->coefficient[i]!=value))return -EIO;
        q->coefficient[i]=value;
    }
    const uint64_t age=now-q->since;
    if(q->phase!=Sample){
        if(timing&AR_PHY_TIMING_CTRL4_DO_CAL)return -EIO;
        if(q->phase==Backoff&&age<1000)return AthIQPending;
        if(agc&AR_PHY_AGC_CONTROL_NF)return AthIQPending;
        const bool pending=test_bit(NFCAL_PENDING,&ah->caldata->cal_flags);
        if(pending&&(!ath9k_hw_getnf(ah,ah->curchan)||r->failed))return -EIO;
        if(q->phase!=RefreshNF){
            ath9k_hw_start_nfcal(ah,true);
            q->phase=RefreshNF;q->since=now;
        }else{
            if(!pending||!(agc&AR_PHY_AGC_CONTROL_ENABLE_NF)||
               (agc&AR_PHY_AGC_CONTROL_NO_UPDATE_NF)||ath_family_rf_killed(r)||r->failed)return -EIO;
            ath9k_hw_reset_calibration(ah,iq);
            q->phase=Sample;q->since=now;++q->attempts;
        }
        return r->failed?-EIO:AthIQPending;
    }
    if((agc&AR_PHY_AGC_CONTROL_NF)||read9287Calibration(r,AR_PHY_CALMODE)!=AR_PHY_CALMODE_IQ||r->failed)
        return -EIO;
    bool valid=!(timing&AR_PHY_TIMING_CTRL4_DO_CAL);
    if(!valid){
        if(age<30000)return AthIQPending;
        REG_CLR_BIT(ah,AR_PHY_TIMING_CTRL4(0),AR_PHY_TIMING_CTRL4_DO_CAL);
        const u32 stopped=read9287Calibration(r,AR_PHY_TIMING_CTRL4(0));
        if(r->failed||(stopped&AR_PHY_TIMING_CTRL4_DO_CAL)||
           (stopped&coefficients)!=q->coefficient[0])return -EIO;
    }else{
        for(unsigned i=0;i<2;i++)if(rx&BIT(i)){
            const u32 pi=read9287Calibration(r,AR_PHY_CAL_MEAS_0(i));
            const u32 pq=read9287Calibration(r,AR_PHY_CAL_MEAS_1(i));
            if(r->failed)return -EIO;
            if(!pi||pq<64||pi/2+pq/2<128)valid=false;
        }
    }
    if(valid){
        if(calibrate(r,false)!=1||iq->calState!=CAL_DONE)return -EIO;
        const u32 final=read9287Calibration(r,AR_PHY_TIMING_CTRL4(0));
        return r->failed||(final&AR_PHY_TIMING_CTRL4_DO_CAL)||
               !(final&AR_PHY_TIMING_CTRL4_IQCORR_ENABLE)?-EIO:AthIQUpdated;
    }
    // No postprocessing ran. CAL_DONE still refers to the original
    // coefficients verified above. Never synthesize a CalValid bit.
    iq->calState=CAL_DONE;
    q->phase=Backoff;q->since=now;
    return q->attempts<2?AthIQPending:AthIQRetained;
}

bool ath_family_restart_periodic_calibration(struct AthFamilyHAL *r)
{
    if(!r->tuned||r->failed||r->nfLoading)return false;
    return !ath9k_hw_reset_calvalid(&r->hw)&&!r->failed;
}
void ath_family_ani_clear_beacon(struct AthFamilyHAL *r)
{
    r->beaconRSSIValid=false;
    r->beaconRSSIFixed=0;
    r->hw.stats.avgbrssi=0;
}
void ath_family_ani_beacon(struct AthFamilyHAL *r,int8_t rssi)
{
    // ANI uses positive RSSI above the noise floor, as supplied by the RX
    // status. Keep fractional precision in the ath9k low-pass filter.
    if(rssi<0)return;
    const unsigned sample=(unsigned)rssi*128U;
    r->beaconRSSIFixed=r->beaconRSSIValid?(9U*r->beaconRSSIFixed+sample)/10U:sample;
    r->beaconRSSIValid=true;
    r->hw.stats.avgbrssi=(r->beaconRSSIFixed+64U)/128U;
}
bool ath_family_ani(struct AthFamilyHAL *r,struct AthFamilyANI *sample)
{
    if(!r->tuned||r->failed||!mci_service(r))return false;
    if(!r->tuned||r->failed||r->nfLoading)return false;
    struct ath_hw *ah=&r->hw;
    ath9k_hw_ani_monitor(ah,&r->current->radio);
    if(r->failed)return false;
    struct ath_cycle_counters *survey=&ah->common.cc_survey;
    *sample=(struct AthFamilyANI){survey->cycles,survey->rx_busy,survey->rx_frame,survey->tx_frame,
        ah->ani.ofdmNoiseImmunityLevel,ah->ani.cckNoiseImmunityLevel,ah->stats.avgbrssi,r->beaconRSSIValid};
    memset(survey,0,sizeof(*survey));
    return true;
}
enum AthFamilyNFResult ath_family_nf_step(struct AthFamilyHAL *r,uint32_t *agcControl)
{
    if(!r->tuned||!r->enhanced||r->failed)return AthFamilyNFFault;
    struct ath_hw *ah=&r->hw;
    *agcControl=REG_READ(ah,AR_PHY_AGC_CONTROL(ah));
    if(r->failed)return AthFamilyNFFault;
    if(*agcControl&AR_PHY_AGC_CONTROL_NF)
        return r->nfLoading?AthFamilyNFLoadPending:AthFamilyNFMeasurementPending;
    if(r->nfLoading){
        ath9k_hw_loadnf_finish(ah,&r->current->radio);
        ath9k_hw_start_nfcal(ah,false);
        if(r->failed)return AthFamilyNFFault;
        r->nfLoading=false;
        return AthFamilyNFLoaded;
    }
    if(!ath9k_hw_getnf(ah,&r->current->radio))
        return r->failed?AthFamilyNFFault:AthFamilyNFMeasurementPending;
    r->nfLoading=true;
    (void)ath9k_hw_loadnf_begin(ah,&r->current->radio);
    return r->failed?AthFamilyNFFault:AthFamilyNFLoadPending;
}

// Helpers used by the upstream hardware slice. The macOS layer supplies
// the approved board/country intersection before any channel reset.
u32 ath_regd_get_band_ctl(struct ath_regulatory *reg,enum nl80211_band band)
{
    if(!reg->regpair)return SD_NO_CTL;
    return band==NL80211_BAND_2GHZ?reg->regpair->reg_2ghz_ctl:reg->regpair->reg_5ghz_ctl;
}
void ath_printk(const char *level,const struct ath_common *common,const char *format,...)
{
    // Diagnose via typed stage and errno at the boundary. The upstream
    // kernel's %pM and other printk formats are incompatible with IOKit.
    (void)level;(void)common;(void)format;
}

/* Common MAC/cycle counters from Linux drivers/net/wireless/ath/hw.c (ISC). */
void ath_hw_setbssidmask(struct ath_common *common)
{
	struct ath_hw *ah = common->ah;
	u32 id1;

	REG_WRITE(ah, AR_STA_ID0, get_unaligned_le32(common->macaddr));
	id1 = REG_READ(ah, AR_STA_ID1) & ~AR_STA_ID1_SADH_MASK;
	id1 |= get_unaligned_le16(common->macaddr + 4);
	REG_WRITE(ah, AR_STA_ID1, id1);

	REG_WRITE(ah, AR_BSSMSKL, get_unaligned_le32(common->bssidmask));
	REG_WRITE(ah, AR_BSSMSKU, get_unaligned_le16(common->bssidmask + 4));
}
EXPORT_SYMBOL(ath_hw_setbssidmask);


/**
 * ath_hw_cycle_counters_update - common function to update cycle counters
 *
 * @common: the ath_common struct for the device.
 *
 * This function is used to update all cycle counters in one place.
 * It has to be called while holding common->cc_lock!
 */
void ath_hw_cycle_counters_update(struct ath_common *common)
{
	u32 cycles, busy, rx, tx;
	struct ath_hw *ah = common->ah;

	/* freeze */
	REG_WRITE(ah, AR_MIBC, AR_MIBC_FMC);

	/* read */
	cycles = REG_READ(ah, AR_CCCNT);
	busy = REG_READ(ah, AR_RCCNT);
	rx = REG_READ(ah, AR_RFCNT);
	tx = REG_READ(ah, AR_TFCNT);

	/* clear */
	REG_WRITE(ah, AR_CCCNT, 0);
	REG_WRITE(ah, AR_RFCNT, 0);
	REG_WRITE(ah, AR_RCCNT, 0);
	REG_WRITE(ah, AR_TFCNT, 0);

	/* unfreeze */
	REG_WRITE(ah, AR_MIBC, 0);

	/* update all cycle counters here */
	common->cc_ani.cycles += cycles;
	common->cc_ani.rx_busy += busy;
	common->cc_ani.rx_frame += rx;
	common->cc_ani.tx_frame += tx;

	common->cc_survey.cycles += cycles;
	common->cc_survey.rx_busy += busy;
	common->cc_survey.rx_frame += rx;
	common->cc_survey.tx_frame += tx;
}
EXPORT_SYMBOL(ath_hw_cycle_counters_update);

int32_t ath_hw_get_listen_time(struct ath_common *common)
{
	struct ath_cycle_counters *cc = &common->cc_ani;
	int32_t listen_time;

	listen_time = (cc->cycles - cc->rx_frame - cc->tx_frame) /
		      (common->clockrate ? common->clockrate * 1000 : 1);

	memset(cc, 0, sizeof(*cc));

	return listen_time;
}
