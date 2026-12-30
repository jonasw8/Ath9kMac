// The production HAL with deterministic BAR, EEPROM and OTP models.
// No MMIO reaches physical hardware.
#include "../Ath9kMac/Hardware/LinuxHAL/StationHAL.h"
#include "../Ath9kMac/Hardware/LinuxHAL/ath9k/hw.h"
#include "../Ath9kMac/Hardware/LinuxHAL/ath9k/reg_wow.h"
#include "../Ath9kMac/Hardware/LinuxHAL/ath9k/ar9003_mac.h"
#include "../Ath9kMac/Hardware/LinuxHAL/ath9k/ar9003_phy.h"
#include <assert.h>
#include <stdio.h>

enum Eeprom { DefaultEEPROM, FourK, Map9287, CompressedEEPROM, CompressedOTP };
struct Fixture {
    struct ath_hw identity;
    uint32_t regs[0x80000/4];
    uint16_t eeprom[0x800];
    uint32_t otp[0x400];
    unsigned eepWord,otpWord,writes,high,low;
    uint32_t rejectWrite,queue,stuck;
    unsigned serdesCount,reads;
    uint32_t serdesWord;
    bool watch9287;
    unsigned premature,calTriggers,refreshMissing;
    bool keepTrigger;
    uint32_t invalidReadRegister;
    unsigned invalidReads,hostResets,hostResetsWithBME,nfLoadReads;
    unsigned txDepth[AthFamilyTxQueues];
    bool owned,edma,otpAvailable,stuckMSIEnable,holdNFLoad;
};
static const uint8_t testMAC[6]={2,1,2,3,4,5};
static const uint32_t descriptor=0x100000,buffer=0x110000,statusRing=0x120000;
static struct Fixture fixture;

static bool readRegister(void *context,uint32_t reg,uint32_t *value)
{
    struct Fixture *f=context;
    const struct ath_hw *ah=&f->identity;
    ++f->reads;
    if(reg>=sizeof(f->regs)){fprintf(stderr,"read outside BAR %#x\n",reg);return false;}
    if(f->owned&&reg==AR_PHY_AGC_CONTROL(ah)&&
       (f->regs[reg/4]&(AR_PHY_AGC_CONTROL_NF|AR_PHY_AGC_CONTROL_ENABLE_NF))==AR_PHY_AGC_CONTROL_NF)
        ++f->nfLoadReads;
    if(reg==f->invalidReadRegister&&f->invalidReads){
        if(f->invalidReads!=UINT32_MAX)--f->invalidReads;
        *value=UINT32_MAX;
        return true;
    }
    if(reg>=AR5416_EEPROM_OFFSET&&reg<AR5416_EEPROM_OFFSET+sizeof(f->eeprom)*2)
        f->eepWord=(reg-AR5416_EEPROM_OFFSET)>>AR5416_EEPROM_S;
    if(f->edma&&reg>=AR9300_OTP_BASE(ah)&&reg<AR9300_OTP_BASE(ah)+sizeof(f->otp))
        f->otpWord=(reg-AR9300_OTP_BASE(ah))/4;
    if(reg==AR_EEPROM_STATUS_DATA(ah))*value=f->eeprom[f->eepWord];
    else if(f->edma&&reg==AR9300_OTP_STATUS(ah))*value=f->otpAvailable?AR9300_OTP_STATUS_VALID:0;
    else if(f->edma&&reg==AR9300_OTP_READ_DATA(ah))*value=f->otp[f->otpWord];
    else if(reg==AR_RTC_STATUS(ah))*value=AR_RTC_STATUS_ON;
    else if(reg==PLL4)*value=f->regs[reg/4]|PLL4_MEAS_DONE;
    else if(reg==(f->edma?AR_PHY_TIMING4:0x9920)){
        *value=f->regs[reg/4];
        if(f->owned&&!(f->stuck&2U))
            *value=f->regs[reg/4]&=~AR_PHY_TIMING4_DO_CAL;
    }else *value=f->regs[reg/4];
    return true;
}
static bool writeRegister(void *context,uint32_t reg,uint32_t value)
{
    struct Fixture *f=context;
    const struct ath_hw *ah=&f->identity;
    if(reg>=sizeof(f->regs)){fprintf(stderr,"write outside BAR %#x\n",reg);return false;}
    if(reg==AR_PCIE_SERDES&&f->serdesCount++%9==5)f->serdesWord=value;
    if(reg==f->rejectWrite)return false;
    // Model a measurement that never starts if triggered before RX owns DMA.
    if(f->watch9287&&reg==0x9920&&(value&AR_PHY_TIMING4_DO_CAL)&&
       !(f->regs[reg/4]&AR_PHY_TIMING4_DO_CAL)){
        ++f->calTriggers;
        const uint32_t agc=f->regs[AR_PHY_AGC_CONTROL(ah)/4];
        // Regression model. Never trigger during NF, or immediately
        // after an NF load that left ENABLE_NF clear.
        if((agc&(AR_PHY_AGC_CONTROL_ENABLE_NF|AR_PHY_AGC_CONTROL_NF|AR_PHY_AGC_CONTROL_NO_UPDATE_NF))
            !=AR_PHY_AGC_CONTROL_ENABLE_NF){++f->refreshMissing;f->stuck|=2U;}
        if(!f->owned){++f->premature;f->stuck|=2U;}
    }
    ++f->writes;
    if(reg==AR_RC&&(value&AR_RC_HOSTIF)){
        ++f->hostResets;
        if(f->owned)++f->hostResetsWithBME;
    }
    if(f->watch9287&&f->keepTrigger&&reg==0x9920&&(f->regs[reg/4]&AR_PHY_TIMING4_DO_CAL))
        value|=AR_PHY_TIMING4_DO_CAL;
    if(reg==AR_PHY_AGC_CONTROL(ah)){
        value&=~AR_PHY_AGC_CONTROL_CAL;
        if(!f->owned||(!f->edma&&!f->watch9287)||!f->holdNFLoad||(value&AR_PHY_AGC_CONTROL_ENABLE_NF))
            value&=~AR_PHY_AGC_CONTROL_NF;
    }
    if(f->edma&&reg==AR_PHY_TX_IQCAL_START(ah))
        value&=~AR_PHY_TX_IQCAL_START_DO_CAL;
    if(reg==AR_Q_TXD&&!(f->stuck&4U)){
        f->regs[AR_Q_TXE/4]&=~value;
        for(unsigned q=0;q<AthFamilyTxQueues;++q)
            if(value&BIT(q))f->txDepth[q]=0;
    }
    if(reg==AR_CR){
        if(value&AR_CR_RXD)value=(f->stuck&1U)?AR_CR_RXE(ah):0;
        else if(f->owned)value=AR_CR_RXE(ah);
    }
    if(f->edma&&(reg==AR_HP_RXDP||reg==AR_LP_RXDP)){
        assert(f->owned&&f->regs[AR_CR/4]&AR_CR_RXE(ah));
        if(reg==AR_HP_RXDP)++f->high;else ++f->low;
    }
    if(f->edma&&f->owned&&value&&reg>=AR_QTXDP(0)&&reg<AR_QTXDP(AthFamilyTxQueues)){
        f->queue=(reg-AR_QTXDP(0))/4;
        assert(f->txDepth[f->queue]<AthFamilyTxDepth);
        ++f->txDepth[f->queue];
        f->regs[AR_Q_TXE/4]|=BIT(f->queue);
    }
    if(reg==AR_Q_TXE&&value&&f->owned){
        assert(!f->edma);
        f->queue=(uint32_t)__builtin_ctz(value);
        value|=f->regs[reg/4]; // Q_TXE is write-one-to-set across legacy QCUs.
    }
    if(reg==AR_RTC_RC(ah)&&value&&!(f->stuck&8U)){
        f->regs[AR_CR/4]=0;f->regs[AR_Q_TXE/4]=0;f->regs[AR_OBS_BUS_1/4]=0;
        memset(f->txDepth,0,sizeof(f->txDepth));
        f->regs[AR_PHY_AGC_CONTROL(ah)/4]&=~AR_PHY_AGC_CONTROL_NF;
    }
    if(reg==AR_INTR_SYNC_CAUSE(ah)||reg==AR_INTR_ASYNC_CAUSE(ah))value=f->regs[reg/4]&~value;
    if(f->stuckMSIEnable&&reg==AR_PCIE_MSI(ah))value|=AR_PCIE_MSI_ENABLE;
    f->regs[reg/4]=value;
    return true;
}
#ifndef ATH9K_TEST_MULTIFAMILY_ADAPTER
static bool dmaOff(void *context){return !((struct Fixture *)context)->owned;}
#endif

static void loadLegacyEEPROM(unsigned word,const void *image,size_t n)
{
    uint16_t check=UINT16_MAX;
    fixture.eeprom[0]=AR5416_EEPROM_MAGIC;
    memcpy(fixture.eeprom+word,image,n);
    for(size_t i=0;i<n/2;++i)check^=fixture.eeprom[word+i];
    fixture.eeprom[word+1]=check;
}
static void fourK(uint8_t modes)
{
    struct ar5416_eeprom_4k q={0};
    q.baseEepHeader.length=sizeof(q);
    q.baseEepHeader.version=0xe00e;
    q.baseEepHeader.regDmn[0]=0x64;
    q.baseEepHeader.opCapFlags=modes;
    q.baseEepHeader.rxMask=q.baseEepHeader.txMask=1;
    memcpy(q.baseEepHeader.macAddr,testMAC,sizeof(testMAC));
    q.modalHeader.xpdGain=3;q.modalHeader.pdGainOverlap=4;
    q.modalHeader.noiseFloorThreshCh[0]=(uint8_t)-96;
    for(unsigned i=0;i<AR_EEPROM_MODAL_SPURS;++i)q.modalHeader.spurChans[i].spurChan=AR_NO_SPUR;
    for(unsigned i=0;i<AR5416_EEP4K_NUM_2G_CAL_PIERS;++i){
        q.calFreqPier2G[i]=(uint8_t)(112+20*i);
        for(unsigned gain=0;gain<AR5416_EEP4K_NUM_PD_GAINS;++gain)
            for(unsigned point=0;point<AR5416_PD_GAIN_ICEPTS;++point){
                q.calPierData2G[0][i].pwrPdg[gain][point]=(uint8_t)(gain*16+point*8);
                q.calPierData2G[0][i].vpdPdg[gain][point]=(uint8_t)(8+gain*16+point*8);
            }
        q.calTargetPower2G[i].bChannel=q.calFreqPier2G[i];
        q.calTargetPower2GHT20[i].bChannel=q.calFreqPier2G[i];
        q.calTargetPower2GHT40[i].bChannel=q.calFreqPier2G[i];
        memset(q.calTargetPower2G[i].tPow2x,24,sizeof(q.calTargetPower2G[i].tPow2x));
        memset(q.calTargetPower2GHT20[i].tPow2x,24,sizeof(q.calTargetPower2GHT20[i].tPow2x));
        memset(q.calTargetPower2GHT40[i].tPow2x,24,sizeof(q.calTargetPower2GHT40[i].tPow2x));
    }
    for(unsigned i=0;i<AR5416_EEP4K_NUM_2G_CCK_TARGET_POWERS;++i){
        q.calTargetPowerCck[i].bChannel=(uint8_t)(112+25*i);
        memset(q.calTargetPowerCck[i].tPow2x,24,sizeof(q.calTargetPowerCck[i].tPow2x));
    }
    loadLegacyEEPROM(AR5416_EEP4K_START_LOC,&q,sizeof(q));
}
static void card9287(bool open)
{
    struct ar9287_eeprom q={0};
    q.baseEepHeader.length=sizeof(q);
    q.baseEepHeader.version=0xe004;
    q.baseEepHeader.regDmn[0]=0x64;
    q.baseEepHeader.opCapFlags=AR5416_OPFLAGS_11G;
    q.baseEepHeader.rxMask=q.baseEepHeader.txMask=3;
    q.baseEepHeader.openLoopPwrCntl=open;
    q.baseEepHeader.pwrTableOffset=-5;
    memcpy(q.baseEepHeader.macAddr,testMAC,6);
    q.modalHeader.xpdGain=3;q.modalHeader.pdGainOverlap=3;
    for(unsigned i=0;i<AR_EEPROM_MODAL_SPURS;++i)q.modalHeader.spurChans[i].spurChan=AR_NO_SPUR;
    for(unsigned i=0;i<3;++i){
        q.calFreqPier2G[i]=112+i*30;
        for(unsigned chain=0;chain<2;++chain){
            q.modalHeader.noiseFloorThreshCh[chain]=-96;
            union cal_data_per_freq_ar9287_u *v=&q.calPierData2G[chain][i];
            if(open){
                v->calDataOpen.pwrPdg[0][0]=20+i;
                v->calDataOpen.vpdPdg[0][0]=40+i;
            }else{
                v->calDataClose.pwrPdg[0][0]=20;v->calDataClose.pwrPdg[1][0]=60;
                v->calDataClose.vpdPdg[0][0]=40+10*chain;v->calDataClose.vpdPdg[1][0]=74+10*chain;
            }
        }
        q.calTargetPowerCck[i].bChannel=q.calTargetPower2G[i].bChannel=q.calFreqPier2G[i];
        q.calTargetPower2GHT20[i].bChannel=q.calTargetPower2GHT40[i].bChannel=q.calFreqPier2G[i];
        memset(q.calTargetPowerCck[i].tPow2x,24,4);
        memset(q.calTargetPower2G[i].tPow2x,24,4);
        memset(q.calTargetPower2GHT20[i].tPow2x,24,8);
        memset(q.calTargetPower2GHT40[i].tPow2x,24,8);
    }
    memset(q.ctlData,255,sizeof(q.ctlData));
    const uint8_t modes[]={1,2,5,7};
    for(unsigned i=0;i<4;++i){
        q.ctlIndex[i]=0x10|modes[i];
        for(unsigned j=0;j<2;++j){
            q.ctlData[i].ctlEdges[j][0]=(struct cal_ctl_edges){112,0x58};
            q.ctlData[i].ctlEdges[j][1]=(struct cal_ctl_edges){172,0x58};
        }
    }
    loadLegacyEEPROM(AR9287_EEP_START_LOC,&q,sizeof(q));
}
static void legacyDefault(uint8_t modes)
{
    struct ar5416_eeprom_def q={0};
    q.baseEepHeader.length=sizeof(q);
    q.baseEepHeader.version=0xe00e;
    q.baseEepHeader.regDmn[0]=(modes&AR5416_OPFLAGS_11A)?0x10:0x64;
    q.baseEepHeader.opCapFlags=modes;
    q.baseEepHeader.rxMask=q.baseEepHeader.txMask=1;
    memcpy(q.baseEepHeader.macAddr,testMAC,sizeof(testMAC));
    q.modalHeader[1].xpdGain=3;q.modalHeader[1].pdGainOverlap=4;
    for(unsigned i=0;i<AR_EEPROM_MODAL_SPURS;++i)q.modalHeader[1].spurChans[i].spurChan=AR_NO_SPUR;
    for(unsigned i=0;i<AR5416_NUM_2G_CAL_PIERS;++i){
        q.calFreqPier2G[i]=(uint8_t)(112+20*i);
        for(unsigned gain=0;gain<AR5416_NUM_PD_GAINS;++gain)
            for(unsigned point=0;point<AR5416_PD_GAIN_ICEPTS;++point){
                q.calPierData2G[0][i].pwrPdg[gain][point]=(uint8_t)(gain*16+point*8);
                q.calPierData2G[0][i].vpdPdg[gain][point]=(uint8_t)(8+gain*16+point*8);
            }
        q.calTargetPower2G[i].bChannel=q.calFreqPier2G[i];
        q.calTargetPower2GHT20[i].bChannel=q.calFreqPier2G[i];
        q.calTargetPower2GHT40[i].bChannel=q.calFreqPier2G[i];
        memset(q.calTargetPower2G[i].tPow2x,24,sizeof(q.calTargetPower2G[i].tPow2x));
        memset(q.calTargetPower2GHT20[i].tPow2x,24,sizeof(q.calTargetPower2GHT20[i].tPow2x));
        memset(q.calTargetPower2GHT40[i].tPow2x,24,sizeof(q.calTargetPower2GHT40[i].tPow2x));
    }
    for(unsigned i=0;i<AR5416_NUM_2G_CCK_TARGET_POWERS;++i){
        q.calTargetPowerCck[i].bChannel=(uint8_t)(112+25*i);
        memset(q.calTargetPowerCck[i].tPow2x,24,sizeof(q.calTargetPowerCck[i].tPow2x));
    }
    q.modalHeader[0].xpdGain=3;
    q.modalHeader[0].pdGainOverlap=4;
    for(unsigned i=0;i<AR_EEPROM_MODAL_SPURS;++i)q.modalHeader[0].spurChans[i].spurChan=AR_NO_SPUR;
    for(unsigned i=0;i<AR5416_NUM_5G_CAL_PIERS;++i){
        q.calFreqPier5G[i]=(uint8_t)(76+17*i);
        for(unsigned gain=0;gain<AR5416_NUM_PD_GAINS;++gain)
            for(unsigned point=0;point<AR5416_PD_GAIN_ICEPTS;++point){
                q.calPierData5G[0][i].pwrPdg[gain][point]=(uint8_t)(gain*16+point*8);
                q.calPierData5G[0][i].vpdPdg[gain][point]=(uint8_t)(8+gain*16+point*8);
            }
        q.calTargetPower5G[i].bChannel=q.calFreqPier5G[i];
        q.calTargetPower5GHT20[i].bChannel=q.calFreqPier5G[i];
        q.calTargetPower5GHT40[i].bChannel=q.calFreqPier5G[i];
        memset(q.calTargetPower5G[i].tPow2x,24,sizeof(q.calTargetPower5G[i].tPow2x));
        memset(q.calTargetPower5GHT20[i].tPow2x,24,sizeof(q.calTargetPower5GHT20[i].tPow2x));
        memset(q.calTargetPower5GHT40[i].tPow2x,24,sizeof(q.calTargetPower5GHT40[i].tPow2x));
    }
    loadLegacyEEPROM(0x100,&q,sizeof(q));
}
static void compressed(bool otp,bool large,bool badBlock,uint8_t modes,uint8_t chains)
{
    uint8_t image[32]={0};
    uint8_t *payload=image+4;
    const uint8_t start=offsetof(struct ar9300_eeprom,macAddr);
    const uint8_t base=offsetof(struct ar9300_eeprom,baseEepHeader);
    const uint8_t mask=base+offsetof(struct ar9300_base_eep_hdr,txrxMask);
    const uint8_t flags=base+offsetof(struct ar9300_base_eep_hdr,opCapFlags);
    unsigned len=0;
    payload[len++]=start;payload[len++]=badBlock?255:6;
    memcpy(payload+len,testMAC,6);len+=6;
    const uint8_t domain=base+offsetof(struct ar9300_base_eep_hdr,regDmn);
    if(modes&AR5416_OPFLAGS_11A){
        payload[len++]=domain-(start+6);payload[len++]=2;
        payload[len++]=0x10;payload[len++]=0;
    }
    payload[len++]=mask-((modes&AR5416_OPFLAGS_11A)?domain+2:start+6);
    payload[len++]=1;payload[len++]=chains;
    payload[len++]=flags-mask-1;payload[len++]=1;payload[len++]=modes;
    payload[len++]=base+offsetof(struct ar9300_base_eep_hdr,rfSilent)-flags-1;
    payload[len++]=1;payload[len++]=0;
    image[0]=(3<<5)|2;image[1]=len>>4;image[2]=(len<<4)|1;image[3]=1;
    unsigned check=0;
    for(unsigned i=0;i<len;++i)check+=payload[i];
    payload[len++]=check&255;payload[len++]=check>>8;

    unsigned at=large?AR9300_BASE_ADDR_4K:AR9300_BASE_ADDR;
    if(otp)fixture.otpAvailable=true;
    for(unsigned i=0;i<len+4;++i,--at){
        if(otp)fixture.otp[at/4]|=(uint32_t)image[i]<<(8*(at%4));
        else fixture.eeprom[at/2]|=(uint16_t)image[i]<<(8*(at%2));
    }
}
struct Chip {uint16_t product,version;uint8_t revision;bool pcie;enum Eeprom eep;};
static const struct Chip chips[]={
    {0x0023,0x00d,2,false,DefaultEEPROM},{0x0024,0x00c,2,true,DefaultEEPROM},
    {0x0027,0x040,1,false,DefaultEEPROM},{0x0029,0x080,2,false,DefaultEEPROM},
    {0x002a,0x080,2,true,DefaultEEPROM},{0x002b,0x0c0,2,true,FourK},
    {0x002c,0x0c0,2,true,FourK},{0x0030,0x1c0,3,true,CompressedEEPROM},
    {0x0032,0x240,1,true,CompressedEEPROM},{0x0033,0x1c0,4,true,CompressedEEPROM},
    {0x0034,0x280,3,true,CompressedOTP},{0x0036,0x2c0,2,true,CompressedOTP},
    {0x0037,0x240,1,true,CompressedEEPROM},
    {0x002d,0x180,2,false,Map9287},{0x002e,0x180,2,true,Map9287}
};
static bool dualBand(struct Chip chip)
{
    return chip.eep==DefaultEEPROM||chip.product==0x0030||chip.product==0x0033||chip.product==0x0034;
}
static void prepareFixtureBands(struct Chip chip,bool badBlock,uint8_t modes)
{
    memset(&fixture,0,sizeof(fixture));
    struct ath_hw *ah=&fixture.identity;
    ah->hw_version.macVersion=chip.version;ah->hw_version.macRev=chip.revision;
    fixture.edma=chip.eep>=CompressedEEPROM;
    fixture.rejectWrite=UINT32_MAX;
    fixture.regs[AR_SREV(ah)/4]=chip.version>=0x40?
        (uint32_t)chip.version<<12|(uint32_t)chip.revision<<8|(chip.pcie?0:AR_SREV_TYPE2_HOST_MODE)|0xffU:
        (uint32_t)chip.version<<4|chip.revision;
    if(chip.eep==DefaultEEPROM)legacyDefault(modes);
    else if(chip.eep==FourK)fourK(modes);
    else if(chip.eep==Map9287)card9287(true);
    else compressed(chip.eep==CompressedOTP,chip.version==0x240,badBlock,modes,0x11);
}
static void prepareFixture(struct Chip chip,bool badBlock)
{
    prepareFixtureBands(chip,badBlock,AR5416_OPFLAGS_11G);
}
static bool txCTSMatches(const void *descriptor,uint8_t rate,uint8_t series)
{
    uint32_t control,duration01,duration23,rateFlags;
    if(fixture.edma){
        const struct ar9003_txc *desc=descriptor;
        control=desc->ctl11;duration01=desc->ctl15;duration23=desc->ctl16;rateFlags=desc->ctl18;
    }else{
        const struct ath_desc *desc=descriptor;
        control=desc->ds_ctl0;duration01=AR5416DESC(desc)->ds_ctl4;
        duration23=AR5416DESC(desc)->ds_ctl5;rateFlags=AR5416DESC(desc)->ds_ctl7;
    }
    const unsigned observed=(duration01&AR_RTSCTSQual0?1:0)|(duration01&AR_RTSCTSQual1?2:0)|
        (duration23&AR_RTSCTSQual2?4:0)|(duration23&AR_RTSCTSQual3?8:0);
    return !(control&AR_RTSEnable)&&!!(control&AR_CTSEnable)==!!series&&
        MS(rateFlags,AR_RTSCTSRate)==rate&&observed==series;
}
#ifdef ATH9K_TEST_MULTIFAMILY_ADAPTER
void familyFixturePrepare(uint16_t product,int mode2,int mode5)
{
    for(unsigned i=0;i<ARRAY_SIZE(chips);++i)
        if(chips[i].product==product){
            // -1 = band absent, 0 = legacy, 20/40 = maximum HT width.
            assert(mode5<0||dualBand(chips[i]));
            assert(mode2>=0||mode5>=0);
            uint8_t modes=0;
            if(mode2>=0){
                modes|=AR5416_OPFLAGS_11G;
                if(mode2<40)modes|=AR5416_OPFLAGS_N_2G_HT40;
                if(mode2==0)modes|=AR5416_OPFLAGS_N_2G_HT20;
            }
            if(mode5>=0){
                modes|=AR5416_OPFLAGS_11A;
                if(mode5<40)modes|=AR5416_OPFLAGS_N_5G_HT40;
                if(mode5==0)modes|=AR5416_OPFLAGS_N_5G_HT20;
            }
            prepareFixtureBands(chips[i],false,modes);
            if(product==0x002d)card9287(false);
            if(product==0x002e||product==0x002d){
                for(unsigned i=0;i<2;++i){
                    fixture.regs[(0x9c10+i*0x1000)/4]=4096;
                    fixture.regs[(0x9c14+i*0x1000)/4]=4096;
                }
            }
            return;
        }
    abort();
}
bool familyFixtureRead(bool owned,uint32_t reg,uint32_t *value)
{
    fixture.owned=owned;
    return readRegister(&fixture,reg,value);
}
bool familyFixtureWrite(bool owned,uint32_t reg,uint32_t value)
{
    fixture.owned=owned;
    return writeRegister(&fixture,reg,value);
}
void familyFixtureWatch9287(bool stuck)
{
    fixture.watch9287=true;
    if(stuck)fixture.stuck|=2U;
    else fixture.stuck&=~2U;
}
unsigned familyFixtureTriggers9287(void)
{
    assert(!fixture.premature&&!fixture.refreshMissing);
    return fixture.calTriggers;
}
void familyFixtureKeepTrigger(void)
{
    fixture.keepTrigger=true;
}
void familyFixtureStall(bool rx,bool reset)
{
    fixture.stuck=(rx?1U:0U)|(reset?8U:0U);
}
void familyFixtureTimeoutIRQ(unsigned kind)
{
    fixture.regs[AR_INTR_ASYNC_CAUSE(&fixture.identity)/4]=kind?AR_INTR_MAC_IRQ:0;
    fixture.regs[AR_ISR/4]=fixture.regs[AR_ISR_RAC/4]=kind?AR_ISR_BCNMISC:0;
    fixture.regs[AR_ISR_S2/4]=(kind&1?AR_ISR_S2_GTT:0)|(kind&2?AR_ISR_S2_CST:0);
}
void familyFixtureIRQRise(uint32_t sync)
{
    fixture.regs[AR_INTR_SYNC_CAUSE(&fixture.identity)/4]|=sync;
}
void familyFixtureIRQReadInvalid(unsigned count)
{
    fixture.invalidReadRegister=AR_INTR_SYNC_CAUSE(&fixture.identity);
    fixture.invalidReads=count;
}
unsigned familyFixtureHostResetsWithBME(void)
{
    return fixture.hostResetsWithBME;
}
void familyFixtureHoldNFLoad(bool hold)
{
    fixture.holdNFLoad=hold;
    if(!hold)fixture.regs[AR_PHY_AGC_CONTROL(&fixture.identity)/4]&=~AR_PHY_AGC_CONTROL_NF;
}
unsigned familyFixtureNFLoadReads(void)
{
    return fixture.nfLoadReads;
}
void familyFixtureHoldNFMeasurement(void)
{
    fixture.regs[AR_PHY_AGC_CONTROL(&fixture.identity)/4]|=
        AR_PHY_AGC_CONTROL_NF|AR_PHY_AGC_CONTROL_ENABLE_NF;
}
void familyFixtureRX(void *status,uint16_t n,bool aggregate,bool moreAggregate)
{
    const uint32_t flags=AR_RxDone|AR_RxFrameOK|(aggregate?AR_RxAggr:0)|(moreAggregate?AR_RxMoreAggr:0);
    if(fixture.edma){
        struct ar9003_rxs *d=status;
        d->ds_info=SM(ATHEROS_VENDOR_ID,AR_DescId);
        d->status2=n;
        d->status5=SM(40,AR_RxRSSICombined);
        d->status11=flags;
    }else{
        struct ath_desc *d=status;
        if(fixture.watch9287)AR5416DESC(d)->ds_rxstatus0=SM(0x1b,AR_RxRate);
        AR5416DESC(d)->ds_rxstatus1=n;
        AR5416DESC(d)->ds_rxstatus4=SM(40,AR_RxRSSICombined);
        AR5416DESC(d)->ds_rxstatus8=flags;
    }
}
void familyFixtureRXMore(void *status)
{
    if(fixture.edma)((struct ar9003_rxs *)status)->status2|=AR_RxMore;
    else AR5416DESC((struct ath_desc *)status)->ds_rxstatus1|=AR_RxMore;
}
void familyFixtureRXCCMP(void *status,unsigned index,bool authenticated)
{
    assert(index<128);
    if(!fixture.edma){
        struct ath_desc *legacy=status;
        AR5416DESC(legacy)->ds_rxstatus8|=AR_RxKeyIdxValid|SM(index,AR_KeyIdx);
        if(!authenticated){
            AR5416DESC(legacy)->ds_rxstatus8&=~AR_RxFrameOK;
            AR5416DESC(legacy)->ds_rxstatus8|=AR_DecryptCRCErr;
        }
        return;
    }
    struct ar9003_rxs *d=status;
    d->status11|=AR_RxKeyIdxValid|SM(index,AR_KeyIdx);
    if(!authenticated){
        d->status11&=~AR_RxFrameOK;
        d->status11|=AR_DecryptCRCErr;
    }
}
void familyFixtureTXOutcome(void *status,uint32_t result,unsigned queue)
{
    assert(queue<AthFamilyTxQueues&&(fixture.regs[AR_Q_TXE/4]&BIT(queue)));
    if(fixture.edma){
        struct ar9003_txs *d=status;
        d->ds_info=SM(ATHEROS_VENDOR_ID,AR_DescId)|AR_TxRxDesc|SM(queue,AR_TxQcuNum);
        d->status3=result;
        d->status8=AR_TxDone;
        assert(fixture.txDepth[queue]);
        if(--fixture.txDepth[queue])return;
    }else{
        struct ath_desc *d=status;
        AR5416DESC(d)->ds_txstatus1=result;
        AR5416DESC(d)->ds_txstatus9=AR_TxDone;
        if(d->ds_link)return; // linked legacy tail, second A-MPDU is still device owned
    }
    fixture.regs[AR_Q_TXE/4]&=~BIT(queue);
}
void familyFixtureTX(void *status,bool ack)
{
    assert(fixture.regs[AR_Q_TXE/4]);
    familyFixtureTXOutcome(status,ack?AR_FrmXmitOK:AR_ExcessiveRetries,
        (unsigned)__builtin_ctz(fixture.regs[AR_Q_TXE/4]));
}
unsigned familyFixtureTXDepth(unsigned queue)
{
    assert(queue<AthFamilyTxQueues);
    return fixture.edma?fixture.txDepth[queue]:!!(fixture.regs[AR_Q_TXE/4]&BIT(queue));
}
void familyFixtureTXBA(void *status,unsigned queue,uint16_t sequence,uint64_t bitmap,unsigned tid)
{
    familyFixtureTXOutcome(status,AR_FrmXmitOK,queue);
    if(!fixture.edma){
        struct ar5416_desc *last=status;
        last->ds_txstatus0=AR_TxBaStatus;
        last->AR_BaBitmapLow=(uint32_t)bitmap;
        last->AR_BaBitmapHigh=(uint32_t)(bitmap>>32);
        last->ds_txstatus9|=SM(sequence,AR_SeqNum)|SM(tid,AR_TxTid);
        return;
    }
    struct ar9003_txs *d=status;
    d->status2=AR_TxBaStatus;
    d->status5=(uint32_t)bitmap;
    d->status6=(uint32_t)(bitmap>>32);
    d->status8|=SM(sequence,AR_SeqNum)|SM(tid,AR_TxTid);
}
bool familyFixtureAggregate(const void *descriptor,bool more)
{
    if(!fixture.edma){
        const struct ar5416_desc *legacy=descriptor;
        return (legacy->ds_ctl1&(AR_IsAggr|AR_MoreAggr))==(AR_IsAggr|(more?AR_MoreAggr:0))&&
            (!!legacy->ds_link==more);
    }
    const struct ar9003_txc *d=descriptor;
    return (d->ctl12&(AR_IsAggr|AR_MoreAggr))==(AR_IsAggr|(more?AR_MoreAggr:0))&&
        (!!d->link==more);
}
bool familyFixtureCCMP(const void *descriptor,unsigned index)
{
    const struct ar9003_txc *d=descriptor;
    return (d->ctl11&AR_DestIdxValid)&&MS(d->ctl12,AR_DestIdx)==index&&
        MS(d->ctl17,AR_EncrType)==ATH9K_KEY_TYPE_AES;
}
uint8_t familyFixtureTXRate(const void *descriptor)
{
    if(fixture.edma)return (uint8_t)((const struct ar9003_txc *)descriptor)->ctl14;
    return (uint8_t)AR5416DESC(descriptor)->ds_ctl3;
}
bool familyFixtureTXCTS(const void *descriptor,uint8_t rate,uint8_t series)
{
    return txCTSMatches(descriptor,rate,series);
}
#else
static struct AthFamilyHAL *create(struct Chip chip,bool badBlock)
{
    prepareFixture(chip,badBlock);
    struct AthFamilyBus bus={&fixture,readRegister,writeRegister,dmaOff};
    return ath_family_create(&bus);
}
static int attach(struct AthFamilyHAL *radio,struct Chip chip,struct AthFamilyBoard *board)
{
    return ath_family_attach(radio,0x168c,chip.product,0x168c,0,chip.version,chip.revision,chip.revision,chip.pcie,board);
}
static void checkChip(struct Chip chip)
{
    struct AthFamilyHAL *radio=create(chip,false);
    struct AthFamilyBoard board;
    const struct ath_hw *ah=&fixture.identity;
    assert(radio);
    int rc=attach(radio,chip,&board);
    if(rc)fprintf(stderr,"attach PCI %04x: %d at %#x\n",chip.product,rc,ath_family_last_failed_register(radio));
    assert(!rc);
    assert(board.enhanced==fixture.edma&&board.band2GHz&&board.rxChains==(chip.product==0x0023?7:chip.eep==Map9287?3:1)&&board.txChains==(chip.eep==Map9287?3:1));
    assert(board.macVersion==chip.version&&board.revision==chip.revision&&memcmp(board.mac,testMAC,6)==0);
    assert(board.ar9485==(chip.version==AR_SREV_VERSION_9485));
    assert(board.ar9565==(chip.product==AR9300_DEVID_AR9565));
    assert(!strcmp(ath_family_calibration_storage(radio),chip.eep==CompressedOTP?"otp":"eeprom"));
    assert(ath_family_cold_stop(radio));
    assert(ath_family_configure_msi(radio,board.enhanced&&!board.ar9485));
    if(board.enhanced){
        const unsigned before=fixture.writes;
        assert(ath_family_tune(radio,2412,false,0,0xe0,20,(UINT64_C(1)<<32)+statusRing)==-EINVAL);
        // The status ring stores its exclusive end, which must also fit.
        assert(ath_family_tune(radio,2412,false,0,0xe0,20,UINT32_MAX-3U)==-EINVAL);
        assert(fixture.writes==before);
    }
    rc=ath_family_tune(radio,2412,false,0,0xe0,20,statusRing);
    if(rc)fprintf(stderr,"reset PCI %04x: %d at %#x\n",chip.product,rc,ath_family_last_failed_register(radio));
    assert(!rc);
    assert((fixture.regs[AR_DIAG_SW/4]&(AR_DIAG_ACK_DIS|AR_DIAG_CTS_DIS))!=0);
    fixture.owned=true;
    if(board.enhanced){
        assert(ath_family_rx_arm_edma(radio));
        assert(ath_family_rx_push(radio,buffer,true)&&ath_family_rx_push(radio,buffer+4096,false));
        assert(fixture.high==1&&fixture.low==1&&board.rxHigh==16&&board.rxLow==128);
    }
    assert(ath_family_rx_start(radio,descriptor,false));
    assert(ath_family_irq_enable(radio,false)==!board.ar9485);
    if(!board.ar9485){
        const unsigned mask=fixture.regs[AR_IMR_S2/4];
        assert(!!(mask&AR_IMR_S2_GTT)==board.enhanced);
        assert(!!(mask&AR_IMR_S2_CST)==(board.ht||board.ht5GHz));
    }
    assert(ath_family_irq_polling(radio));
    int calibrated=0;
    for(unsigned i=0;i<100&&!calibrated;++i)calibrated=ath_family_calibrate(radio,false);
    assert(calibrated>0);
    const uint8_t testBSSID[6]={2,3,4,5,6,7};
    assert(ath_family_set_station(radio,testBSSID,1,true,true));
    _Alignas(4) uint8_t scratch[AthFamilyLegacyDescriptorBytes];
    const uint64_t highBase=UINT64_C(1)<<32;
    memset(scratch,0xa5,sizeof(scratch));
    assert(!ath_family_rx_descriptor(scratch,highBase+128,buffer));
    assert(!ath_family_rx_descriptor(scratch,0,highBase-4095));
    assert(!ath_family_rx_descriptor(scratch,0,UINT64_MAX));
    assert(((uint8_t *)scratch)[0]==0xa5);
    assert(ath_family_rx_descriptor(scratch,highBase-128,highBase-4096));
    if(board.enhanced)assert(!ath_family_rx_push(radio,highBase+buffer,true));
    else assert(!ath_family_rx_start(radio,highBase+descriptor,false));
    ath_family_rx_descriptor(scratch,descriptor+128,buffer);
    struct AthFamilyRX rx;
    if(board.enhanced)memset(scratch,0,sizeof(scratch));
    assert(ath_family_rx_status(radio,scratch,&rx)==AthFamilyPending);
    if(board.enhanced){
        struct ar9003_rxs *d=(void *)scratch;
        d->ds_info=SM(ATHEROS_VENDOR_ID,AR_DescId);
        d->status2=61;d->status11=AR_RxDone|AR_RxFrameOK;
    }else{
        struct ath_desc *d=(void *)scratch;
        AR5416DESC(d)->ds_rxstatus1=61;
        AR5416DESC(d)->ds_rxstatus8=AR_RxDone|AR_RxFrameOK;
    }
    assert(ath_family_rx_status(radio,scratch,&rx)==AthFamilyComplete&&rx.bytes==61&&!rx.bad);
    struct AthFamilyTXPlan plan={.rates={0x0b,0x1b},.tries={3,2},.duration={58,714},.ctsRate=0x1b,.ctsSeries=1};
    assert(!ath_family_tx_descriptor(radio,scratch,highBase+buffer,60,64,&plan));
    assert(!ath_family_tx_descriptor(radio,scratch,highBase-59,60,64,&plan));
    assert(!ath_family_tx_start(radio,0,highBase+descriptor));
    assert(ath_family_tx_descriptor(radio,scratch,highBase-60,60,64,&plan));
    assert(ath_family_tx_descriptor(radio,scratch,buffer,60,64,&plan)&&txCTSMatches(scratch,0x1b,1));
    struct AthFamilyRadioStats ceilings={0};
    ath_family_radio_stats(radio,&ceilings);
    assert(ceilings.powerCeiling==20&&ceilings.descriptorCeiling>0&&ceilings.descriptorCeiling<=20);
    assert(ath9287_olpc_field(-90)==32&&ath9287_olpc_field(-32)==32&&ath9287_olpc_field(-1)==63);
    assert(!ath9287_olpc_field(0)&&ath9287_olpc_field(31)==31&&ath9287_olpc_field(101)==31);
    if(board.ar9565)assert((((const struct ar9003_txc *)scratch)->info&0xffU)==0x18U);
    plan.ctsSeries=4; // A protection bit may only refer to a populated series.
    assert(!ath_family_tx_descriptor(radio,scratch,buffer,60,64,&plan));
    plan.ctsSeries=1;plan.noAck=true;
    assert(!ath_family_tx_descriptor(radio,scratch,buffer,60,64,&plan));
    plan.noAck=false;plan.ctsSeries=plan.ctsRate=plan.tries[1]=0;
    assert(ath_family_tx_descriptor(radio,scratch,buffer,60,64,&plan)&&txCTSMatches(scratch,0,0));
    assert(ath_family_tx_start(radio,0,descriptor));
    struct AthFamilyTX tx={0};
    if(board.enhanced){
        struct ar9003_txs *d=(void *)scratch;
        memset(scratch,0,sizeof(scratch));
        d->ds_info=SM(ATHEROS_VENDOR_ID,AR_DescId)|AR_TxRxDesc|SM(fixture.queue,AR_TxQcuNum);
        d->status3=AR_FrmXmitOK;d->status8=AR_TxDone;
    }else{
        struct ath_desc *d=(void *)scratch;
        AR5416DESC(d)->ds_txstatus1=AR_FrmXmitOK;
        AR5416DESC(d)->ds_txstatus9=AR_TxDone;
        if(d->ds_link)return; // linked legacy tail, second A-MPDU is still device owned
    }
    fixture.regs[AR_Q_TXE/4]|=BIT(fixture.queue);
    assert(ath_family_tx_complete(radio,scratch,&plan,&tx)==(board.enhanced?AthFamilyComplete:AthFamilyPending));
    fixture.regs[AR_Q_TXE/4]=0;
    fixture.txDepth[0]=0;
    const size_t final=board.enhanced?offsetof(struct ar9003_txs,status8):
        offsetof(struct ar5416_desc,ds_txstatus9);
    uint32_t done=get_unaligned_le32(scratch+final);
    put_unaligned_le32(done|SM(3,AR_FinalTxIdx),scratch+final);
    assert(ath_family_tx_complete(radio,scratch,&plan,&tx)==AthFamilyFault);
    put_unaligned_le32(done,scratch+final);
    assert(ath_family_tx_complete(radio,scratch,&plan,&tx)==AthFamilyComplete&&tx.acked&&!tx.finalSeries&&!tx.retries);
    assert(ath_family_dma_stop(radio));
    fixture.owned=false;
    assert(ath_family_sleep(radio)&&ath_family_wake(radio));
    assert(ath_family_tune(radio,2417,false,0,0xe0,0,statusRing)==0);
    assert(!ath_family_tx_start(radio,0,descriptor)&&!ath_family_set_station(radio,testBSSID,1,true,true));
    fixture.owned=true;
    if(board.enhanced)assert(ath_family_rx_arm_edma(radio));
    assert(ath_family_rx_start(radio,descriptor,true));
    const int fft=ath_family_survey_stream(radio,true,false,true);
    assert(fft==AthSurveyFFT||(!board.enhanced&&fft==AthSurveyOff));
    if(fft)assert(ath_family_survey(radio,true,false)<0);
    assert(!ath_family_tx_start(radio,0,descriptor));
    assert(ath_family_dma_stop(radio));fixture.owned=false;
    printf("PCI 168c:%04x SREV %x.%u, %s attach/reset/RX/TX/stop/sleep/passive passed\n",
           chip.product,chip.version,chip.revision,board.enhanced?"EDMA":"legacy");
    ath_family_destroy(radio);
}
static void checkAR9565Board(struct Chip chip)
{
    struct AthFamilyBoard board;
    struct AthFamilyHAL *radio=create(chip,false);
    compressed(false,false,false,AR5416_OPFLAGS_11A|AR5416_OPFLAGS_11G|AR5416_OPFLAGS_N_2G_HT40,0x11);
    assert(!attach(radio,chip,&board)&&board.ar9565&&board.ccmpRX&&board.ht&&!board.ht40&&!board.band5GHz);
    assert(!strcmp(ath_family_calibration_storage(radio),"eeprom"));
    const unsigned writes=fixture.writes;
    assert(ath_family_tune(radio,2412,true,1,0xe0,20,statusRing)==-EINVAL&&fixture.writes==writes);
    assert(!ath_family_tune(radio,2412,true,0,0xe0,20,statusRing));
    ath_family_destroy(radio);

    radio=create(chip,false);
    compressed(false,false,false,AR5416_OPFLAGS_11G|AR5416_OPFLAGS_N_2G_HT40,0x11);
    const unsigned payload=AR9300_BASE_ADDR-4;
    fixture.eeprom[payload/2]^=1U<<(8*(payload%2)); // Header present, invalid record checksum.
    assert(!attach(radio,chip,&board)&&board.ht40);
    assert(!strcmp(ath_family_calibration_storage(radio),"otp"));
    assert(!ath_family_tune(radio,2412,true,1,0xe0,20,statusRing));
    assert(!ath_family_tune(radio,2432,true,-1,0xe0,20,statusRing));
    ath_family_destroy(radio);

    radio=create(chip,false);
    compressed(false,false,false,AR5416_OPFLAGS_11G|AR5416_OPFLAGS_N_2G_HT20,0x11);
    assert(!attach(radio,chip,&board)&&!board.ht&&!board.ht40&&!board.shortGI20);
    assert(ath_family_tune(radio,2412,true,0,0xe0,20,statusRing)==-EINVAL);
    assert(!ath_family_tune(radio,2412,false,0,0xe0,20,statusRing));
    ath_family_destroy(radio);
    puts("AR9565 board data: EEPROM preference, invalid EEPROM fallback to OTP and 2 GHz width limits passed");
}
static void checkAR9565IQ(struct Chip chip)
{
    struct AthFamilyBoard board;
    struct AthFamilyHAL *radio=create(chip,false);
    assert(!attach(radio,chip,&board)&&!ath_family_tune(radio,2412,true,0,0xe0,20,statusRing));
    assert(!strcmp(ath_family_ar9565_rx_iq_status(radio),"pending"));
    fixture.owned=true;
    assert(ath_family_rx_arm_edma(radio)&&ath_family_rx_start(radio,descriptor,false));
    const unsigned corr=AR_PHY_RX_IQCAL_CORR_B0/4;
    const u32 initial=fixture.regs[corr];
    const struct {
        u32 i,q,iq;
        const char *status;
    } samples[]={
        {0,0,0,"skipped-low-signal"},
        {4096,4096,16,"programmed"},
        {4096,4096,4096,"skipped-saturation"},
        {4096,4096,(u32)-4096,"skipped-saturation"},
        {64,4096,0,"skipped-saturation"}
    };
    u32 programmed=initial;
    for(unsigned i=0;i<ARRAY_SIZE(samples);++i){
        fixture.regs[AR_PHY_CAL_MEAS_0(0)/4]=samples[i].i;
        fixture.regs[AR_PHY_CAL_MEAS_1(0)/4]=samples[i].q;
        fixture.regs[AR_PHY_CAL_MEAS_2(0)/4]=samples[i].iq;
        if(i)assert(ath_family_restart_periodic_calibration(radio));
        int result=0;
        for(unsigned poll=0;poll<8&&!result;++poll)result=ath_family_calibrate(radio,false);
        assert(result>0&&!strcmp(ath_family_ar9565_rx_iq_status(radio),samples[i].status));
        if(i==1){
            programmed=fixture.regs[corr];
            assert(MS(programmed,AR_PHY_RX_IQCAL_CORR_IQCORR_Q_I_COFF)==0x7fU);
            assert(programmed&AR_PHY_RX_IQCAL_CORR_IQCORR_ENABLE);
        }else assert(fixture.regs[corr]==programmed);
    }
    assert(ath_family_dma_stop(radio));
    fixture.owned=false;
    ath_family_destroy(radio);
    puts("AR9565 RX IQ: usable sample, signed saturation and preservation of previous coefficients passed");
}
static void checkAR9485Polling(struct Chip chip)
{
    struct AthFamilyBoard board;
    struct AthFamilyHAL *radio=create(chip,false);
    const u32 msi=AR_PCIE_MSI(&fixture.identity);
    assert(!attach(radio,chip,&board));
    // On the real AR9485 the INI sets bit 0 and it can read back as 1.
    fixture.stuckMSIEnable=true;
    assert(!ath_family_tune(radio,2432,true,0,0xe0,20,statusRing));
    assert(fixture.regs[msi/4]==0x00a0c9c9U);

    assert(ath_family_cold_stop(radio));
    assert(fixture.regs[msi/4]==0x00a0c9c9U);
    assert(ath_family_configure_msi(radio,true));
    assert(!ath_family_tune(radio,2412,true,0,0xe0,20,statusRing));
    fixture.owned=true;
    assert(!ath_family_irq_enable(radio,true)&&ath_family_irq_enable(radio,false));
    assert(ath_family_irq_polling(radio)&&ath_family_dma_stop(radio));
    assert(!ath_family_configure_msi(radio,true));
    fixture.owned=false;
    assert(ath_family_configure_msi(radio,false));

    assert(!ath_family_tune(radio,2412,false,0,0xe0,0,statusRing));
    fixture.owned=true;
    assert(!ath_family_irq_enable(radio,false));
    assert(ath_family_irq_polling(radio));
    const u32 cause=AR_INTR_SYNC_CAUSE(&fixture.identity);
    fixture.regs[cause/4]=AR_INTR_SYNC_HOST1_PERR;
    const struct AthFamilyIRQ irq=ath_family_irq_service(radio);
    assert(irq.flags==(AthFamilyIRQHandled|AthFamilyIRQFatal|AthFamilyIRQParity));
    assert(irq.syncCause==AR_INTR_SYNC_HOST1_PERR&&!fixture.regs[cause/4]);
    assert(ath_family_dma_stop(radio));

    fixture.owned=false;
    const u32 priorityGate=AR_INTR_PRIO_SYNC_ENABLE(&fixture.identity);
    fixture.invalidReadRegister=priorityGate;
    fixture.invalidReads=UINT32_MAX;
    assert(ath_family_tune(radio,2432,true,0,0xe0,20,statusRing)==-EIO);
    assert(ath_family_last_failed_register(radio)==priorityGate&&!fixture.hostResetsWithBME);
    assert(!ath_family_cold_stop(radio));
    fixture.invalidReads=0;
    assert(ath_family_cold_stop(radio));
    assert(!ath_family_tune(radio,2432,true,0,0xe0,20,statusRing));
    assert(fixture.regs[msi/4]==0x00a0c9c9U&&!fixture.hostResetsWithBME);
    ath_family_destroy(radio);
    puts("AR9485 polling: INI MSI bit retained, fatal cause preserved, real mask errors rejected");
}
static void checkIRQ(struct Chip chip)
{
    struct AthFamilyBoard board;
    struct AthFamilyHAL *radio=create(chip,false);
    assert(!attach(radio,chip,&board));
    assert(!ath_family_tune(radio,2432,true,0,0xe0,20,statusRing));
    const uint32_t cause=AR_INTR_SYNC_CAUSE(&fixture.identity);
    fixture.owned=true;
    assert(ath_family_irq_polling(radio));
    fixture.invalidReadRegister=cause;
    fixture.invalidReads=1;
    struct AthFamilyIRQ irq=ath_family_irq_service(radio);
    assert(!(irq.flags&AthFamilyIRQFatal)&&irq.retriedReads==1&&!irq.syncCause);
    assert(!fixture.hostResetsWithBME);

    fixture.regs[cause/4]=AR_INTR_SYNC_LOCAL_TIMEOUT;
    irq=ath_family_irq_service(radio);
    assert(irq.flags==AthFamilyIRQHandled&&irq.syncCause==AR_INTR_SYNC_LOCAL_TIMEOUT);
    assert(!fixture.regs[cause/4]);

    const uint32_t fault=AR_INTR_SYNC_RADM_CPL_TIMEOUT|AR_INTR_SYNC_HOST1_PERR;
    fixture.regs[cause/4]=fault;
    irq=ath_family_irq_service(radio);
    assert(irq.flags==(AthFamilyIRQHandled|AthFamilyIRQFatal|AthFamilyIRQCompletionTimeout|AthFamilyIRQParity));
    assert(irq.syncCause==fault&&(irq.pending&ATH9K_INT_FATAL));
    assert(!fixture.hostResetsWithBME&&fixture.regs[cause/4]==AR_INTR_SYNC_RADM_CPL_TIMEOUT);
    assert(ath_family_dma_stop(radio));
    assert(!ath_family_cold_stop(radio));
    fixture.owned=false;
    const unsigned beforeReset=fixture.hostResets;
    assert(ath_family_cold_stop(radio)&&fixture.hostResets==beforeReset+1);
    assert(!fixture.hostResetsWithBME&&!fixture.regs[cause/4]);
    assert(!ath_family_tune(radio,2432,true,0,0xe0,20,statusRing));

    fixture.owned=true;
    fixture.invalidReads=UINT32_MAX;
    irq=ath_family_irq_service(radio);
    assert(irq.flags==(AthFamilyIRQFatal|AthFamilyIRQAccess));
    assert(irq.syncCause==UINT32_MAX&&irq.retriedReads==2&&ath_family_last_failed_register(radio)==cause);
    fixture.owned=false;
    const unsigned beforeFailure=fixture.writes;
    assert(!ath_family_cold_stop(radio)&&fixture.writes==beforeFailure);
    fixture.invalidReads=0;
    fixture.regs[AR_SREV(&fixture.identity)/4]=UINT32_MAX;
    assert(!ath_family_cold_stop(radio)&&fixture.writes==beforeFailure);
    ath_family_destroy(radio);
    printf("PCI 168c:%04x IRQ: transient reads, real timeout, BME-off reset and lost BAR guards passed\n",chip.product);
}
static void check5GHz(struct Chip chip,bool fiveOnly)
{
    prepareFixtureBands(chip,false,AR5416_OPFLAGS_11A|(fiveOnly?0:AR5416_OPFLAGS_11G));
    struct AthFamilyBus bus={&fixture,readRegister,writeRegister,dmaOff};
    struct AthFamilyHAL *radio=ath_family_create(&bus);
    struct AthFamilyBoard board;
    const int attached=attach(radio,chip,&board);
    if(attached)fprintf(stderr,"5 GHz attach PCI %04x: %d\n",chip.product,attached);
    assert(!attached&&board.band5GHz&&board.band2GHz!=fiveOnly&&board.ht5GHz&&board.ht40_5GHz);
    assert(ath_family_tune(radio,5765,true,1,0x10,20,statusRing)==-EINVAL); // Overlapping HT40 pair.
    assert(ath_family_tune(radio,5260,true,0,0x10,20,statusRing)==-EINVAL); // DFS transmit.
    assert(ath_family_tune(radio,5745,true,0,SD_NO_CTL,20,statusRing)==-EINVAL);
    const int passive=ath_family_tune(radio,5260,false,0,0x10,0,statusRing);
    if(passive)fprintf(stderr,"5 GHz passive PCI %04x: %d at %#x\n",chip.product,passive,ath_family_last_failed_register(radio));
    assert(!passive);
    fixture.owned=true;
    if(board.enhanced)assert(ath_family_rx_arm_edma(radio));
    assert(ath_family_rx_start(radio,0x100000,true));
    assert(ath_family_survey(radio,true,false)==AthSurveyOff);
    assert(ath_family_survey(radio,true,true)==AthSurveyRadar);
    assert(!ath_family_tx_start(radio,0,0x100000));
    assert(ath_family_dma_stop(radio));fixture.owned=false;
    const uint8_t bssid[6]={2,3,4,5,6,7};
    assert(!ath_family_set_station(radio,bssid,1,true,true));
    const uint8_t other[6]={2,3,4,5,6,8},group[6]={1,0,0,0,0,0};
    assert(ath_family_tune_dfs_client(radio,5500,true,0x10,21,statusRing,bssid)==-EINVAL);
    assert(ath_family_tune_dfs_client(radio,5500,true,0x10,20,statusRing,group)==-EINVAL);
    assert(ath_family_tune_dfs_client(radio,5745,true,0x10,20,statusRing,bssid)==-EINVAL);
    assert(!ath_family_tune_dfs_client(radio,5500,true,0x10,20,statusRing,bssid));
    assert(!ath_family_set_station(radio,bssid,1,true,true));
    assert(!ath_family_tx_start(radio,0,0x100000));
    assert(ath_family_survey(radio,false,true)==AthSurveyRadar);
    assert(!ath_family_set_station(radio,other,1,true,true));
    assert(!ath_family_tx_start(radio,0,0x100000));
    assert(ath_family_set_station(radio,bssid,1,true,true));
    assert(ath_family_tx_quiet(radio));
    assert(!ath_family_tx_start(radio,0,0x100000));
    assert(ath_family_dma_stop(radio));
    const int wide=ath_family_tune(radio,5745,true,1,0x10,20,statusRing);
    if(wide)fprintf(stderr,"5 GHz HT40 PCI %04x: %d at %#x\n",chip.product,wide,ath_family_last_failed_register(radio));
    assert(!wide&&ath_family_set_station(radio,bssid,1,true,true));
    assert(ath_family_survey(radio,true,true)==AthSurveyOff);
    assert(ath_family_cold_stop(radio));
    ath_family_destroy(radio);
    printf("PCI 168c:%04x 5 GHz: passive DFS, regulatory guards and HT40 reset passed\n",chip.product);
}
static void checkOptionalFeatures(void)
{
    static _Alignas(4096) uint8_t page[4096];
    const uint8_t testBSSID[6]={2,3,4,5,6,7};
    const unsigned boards[]={5,8,10,11};
    for(unsigned i=0;i<ARRAY_SIZE(boards);++i){
        const struct Chip chip=chips[boards[i]];
        const bool mci=chip.product==0x0034||chip.product==0x0036;
        struct AthFamilyBoard board;
        struct AthFamilyHAL *radio=create(chip,false);
        assert(radio&&!attach(radio,chip,&board));
        assert(ath_family_cold_stop(radio));
        assert(!ath_family_magic_sleep(radio));
        if(mci){
            assert(!ath_family_options(radio,false,true,UINT64_C(0x100800000),page));
            assert(!ath_family_options(radio,false,true,0,NULL));
            assert(!ath_family_options(radio,false,true,0x800001,page));
        }
        memset(page,0,sizeof(page));
        assert(ath_family_options(radio,true,true,0x800000,page));
        assert(ath_family_paprd_request(radio,true));
        assert(!ath_family_tune(radio,2412,true,0,0xe0,20,statusRing));
        assert(!ath_family_options(radio,false,false,0,NULL));
        assert(!ath_family_paprd_next(radio));
        struct AthFamilyRadioStats stats={0};
        ath_family_radio_stats(radio,&stats);
        assert(!stats.antennaActive&&!stats.paprdActive&&stats.mciActive==mci);
        assert(stats.btScheme==(mci?ATH_BTCOEX_CFG_MCI:ATH_BTCOEX_CFG_3WIRE));
        assert(ath_family_coexist_tick(radio,1)&&ath_family_coexist_tick(radio,21));
        assert(ath_family_coexist_tick(radio,25)&&ath_family_coexist_tick(radio,46));
        ath_family_radio_stats(radio,&stats);
        assert(stats.wireSamples==(mci?0U:2U)&&stats.wireReleases==(mci?0U:1U));
        assert(ath_family_set_station(radio,testBSSID,1,true,true));
        const unsigned original=fixture.regs[AR_TIME_OUT/4],slot=fixture.regs[AR_D_GBL_IFS_SLOT/4];
        unsigned floor=0,cap=0;
        assert(ath_family_dynack(radio,0,&floor,&cap)&&cap>floor&&cap<=600);
        assert(fixture.regs[AR_RX_FILTER/4]&ATH9K_RX_FILTER_CONTROL);
        assert(!ath_family_dynack(radio,cap+1,NULL,NULL));
        assert(!ath_family_dynack(radio,floor-1,NULL,NULL));
        assert(ath_family_dynack(radio,floor,NULL,NULL));
        assert(ath_family_dynack(radio,0,NULL,NULL));
        assert(fixture.regs[AR_TIME_OUT/4]==original&&fixture.regs[AR_D_GBL_IFS_SLOT/4]==slot);
        assert(!ath_family_magic_sleep(radio));
        assert(ath_family_dma_stop(radio));
        ath_family_radio_stats(radio,&stats);
        assert(!stats.mciActive);
        fixture.owned=true;
        assert(!ath_family_magic_sleep(radio));
        fixture.owned=false;
        if(board.enhanced){
            assert(!ath_family_wow_sleep(radio,false,false));
            struct AthFamilyProfiles before;
            fixture.regs[AR_PCIE_PHY_REG3/4]&=~BIT(13);
            assert(ath_family_wow_triggers(radio,false,false,true));
            ath_family_profiles(radio,&before);
            assert(before.wowSaved&&(fixture.regs[AR_PCIE_PHY_REG3/4]&BIT(13)));
            assert(!ath_family_magic_sleep(radio));
            fixture.regs[AR_PCIE_PHY_REG3/4]|=BIT(7);
            assert(ath_family_wake(radio));
            assert(ath_family_magic_resume(radio)!=UINT32_MAX);
            struct AthFamilyProfiles after;
            ath_family_profiles(radio,&after);
            assert(!after.wowSaved&&after.wowRestores==before.wowRestores+1);
            assert((fixture.regs[AR_PCIE_PHY_REG3/4]&(BIT(7)|BIT(13)))==BIT(7));
            fixture.regs[AR_PCIE_PHY_REG3/4]|=BIT(13);
            assert(ath_family_wow_patterns(radio,false,false,true,true));
            assert((fixture.regs[AR_WOW_TB_PATTERN(2)/4]&255)==0x08);
            assert((fixture.regs[AR_WOW_TB_PATTERN(3)/4]&255)==0x88);
            assert((fixture.regs[AR_WOW_TB_MASK(2)/4]&65535)==0x0e);
            assert(ath_family_wake(radio)&&ath_family_magic_resume(radio)!=UINT32_MAX);
            assert(fixture.regs[AR_PCIE_PHY_REG3/4]&BIT(13));
            assert(ath_family_wow_sleep(radio,true,true));
            assert(ath_family_wake(radio));
            assert(ath_family_magic_resume(radio)!=UINT32_MAX);
            assert(ath_family_magic_sleep(radio));
            assert(ath_family_wake(radio));
            assert(ath_family_magic_resume(radio)!=UINT32_MAX);
        }else assert(!ath_family_magic_sleep(radio));
        assert(ath_family_cold_stop(radio));
        ath_family_destroy(radio);
    }
    puts("Coexistence: three-wire, MCI DMA gates, single-stream PAPRD exclusion and open-link WoW resume passed");
}
#include "../Ath9kMac/Hardware/LinuxHAL/OEMProfiles.h"
#include "../Ath9kMac/Hardware/LinuxHAL/MCIActivity.h"
static void test_radio_policy(void)
{
    unsigned matches=0;
    for(unsigned i=0;i<sizeof(athFamilyProfiles)/sizeof(athFamilyProfiles[0]);++i){
        const struct AthFamilyOEM *o=&athFamilyProfiles[i];
        assert(ath_family_oem(o->product,o->vendor,o->subsystem)==o->flags);
        ++matches;
    }
    assert(matches==136&&!ath_family_oem(0x0036,0xffff,0xffff));
    assert(ath_family_oem(0x0036,0x168c,0x9901)==OEM_BT_ANT_DIV);
    assert(ath_family_oem(0x0036,0x105b,0xe068)==OEM_AR9565_1ANT);
    assert(ath_family_oem(0x002a,0x1a3b,0x1c71)&OEM_D3_L1_WAR);
    struct AthWireActivity w={0};
    for(unsigned i=0;i<=23;++i)ath_wire_sample(&w,45*i,i<15);
    assert(w.priority&&w.scanning&&ath_wire_release(&w,w.period+4));
    assert(ath_wire_delay(&w,w.period)>0&&ath_wire_delay(&w,w.period)<=4);
    w.released=true;assert(ath_wire_delay(&w,w.period+4)==ATH_BTCOEX_DEF_BT_PERIOD-4);
    for(unsigned i=24;i<=46;++i)ath_wire_sample(&w,45*i,i<27);
    assert(w.priority&&!w.scanning&&!ath_wire_release(&w,w.period+4));
    ath_wire_sample(&w,w.period+1500,true);
    assert(!w.priority&&!w.scanning&&w.hits==1);
    struct AthMCIActivity a={0};uint8_t msg[16]={0};unsigned mask;
    msg[5]=MCI_GPM_COEX_BT_PROFILE_INFO;msg[6]=MCI_GPM_COEX_PROFILE_A2DP;msg[7]=3;msg[8]=1;
    assert(ath_mci_event(&a,msg,1)&&ath_mci_priority(&a,2,&mask)==8&&mask==8);
    assert(!ath_mci_realtime(&a,2));
    struct AthMCIActivity call={0};
    call.profile[2]=MCI_GPM_COEX_PROFILE_VOICE;
    call.expiry[2]=300;
    assert(ath_mci_realtime(&call,299)==4);
    assert(!ath_mci_realtime(&call,300));
    msg[8]=0;assert(ath_mci_event(&a,msg,3)&&!ath_mci_priority(&a,4,&mask));
    msg[5]=MCI_GPM_COEX_BT_STATUS_UPDATE;msg[6]=0;msg[7]=7;msg[8]=1;
    assert(ath_mci_event(&a,msg,9)&&ath_mci_priority(&a,10,&mask)==128);
    assert(!ath_mci_priority(&a,3009,&mask)&&!mask);
    msg[7]=8;assert(!ath_mci_event(&a,msg,3010));
}
static void testWatchdog(void)
{
    const struct Chip chip=chips[7];
    for(unsigned kind=0;kind<3;++kind){
        struct AthFamilyHAL *hal=create(chip,false);
        struct AthFamilyBoard board;
        assert(!attach(hal,chip,&board));
        assert(!ath_family_tune(hal,2412,true,0,0xe0,kind==1?20:0,statusRing));
        fixture.owned=true;
        const uint32_t signature=kind==2?0x04000b09:0x1300000a;
        for(unsigned i=0;i<2;++i){
            fixture.regs[AR_INTR_ASYNC_CAUSE(&fixture.identity)/4]=AR_INTR_MAC_IRQ;
            fixture.regs[AR_INTR_SYNC_CAUSE(&fixture.identity)/4]=0;
            fixture.regs[AR_ISR/4]=AR_ISR_BCNMISC;
            fixture.regs[AR_ISR_RAC/4]=AR_ISR_BCNMISC;
            fixture.regs[AR_ISR_S2/4]=AR_ISR_S2_BB_WATCHDOG;
            fixture.regs[AR_PHY_WATCHDOG_STATUS/4]=signature;
            const struct AthFamilyIRQ irq=ath_family_irq_service(hal);
            assert((irq.flags&AthFamilyIRQBaseband)&&irq.watchdog==signature);
            assert(!!(irq.flags&AthFamilyIRQFatal)==(kind!=0||i!=0));
        }
        fixture.owned=false;
        assert(ath_family_cold_stop(hal));
        ath_family_destroy(hal);
    }
    puts("b5: passive BB watchdog, repeated event, active TX and OFDM failure passed");
}
static void beta5Profiles(void)
{
    for(unsigned mode=1;mode<=4;mode++){
        const struct Chip chip=chips[7];
        struct AthFamilyHAL *hal=create(chip,false);
        memset(fixture.eeprom,0,sizeof(fixture.eeprom));
        compressed(false,false,false,AR5416_OPFLAGS_11A|AR5416_OPFLAGS_11G,0x77);
        struct AthFamilyBoard board;
        assert(!attach(hal,chip,&board)&&board.txChains==7);
        const bool five=mode<=2;
        assert(!ath_family_tune(hal,five?5745:2412,true,mode==2||mode==3,five?0x10:0xe0,20,statusRing));
        struct AthFamilyProfiles data;
        ath_family_profiles(hal,&data);
        assert(data.iniChecks&&data.iniMode==mode&&!data.iniMismatch&&data.iniCount==21);
        struct AthFamilyTXPlan tx={.rates={0x8a,0x82},.tries={2,2},.duration={80,140},.reduceChains=true};
        uint32_t storage[AthFamilyLegacyDescriptorBytes/4];
        const struct ar9003_txc *d=(const void *)storage;
        assert(ath_family_tx_descriptor(hal,storage,buffer,60,64,&tx));
        assert(MS(d->ctl18,AR_ChainSel0)==3&&MS(d->ctl18,AR_ChainSel1)==3);
        tx.stbcSeries=2;
        assert(ath_family_tx_descriptor(hal,storage,buffer,60,64,&tx)&&MS(d->ctl18,AR_ChainSel0)==7);
        tx.stbcSeries=0;tx.rates[1]=0x91;
        assert(ath_family_tx_descriptor(hal,storage,buffer,60,64,&tx)&&MS(d->ctl18,AR_ChainSel0)==7);
        tx.rates[1]=0x82;tx.reduceChains=false;
        assert(ath_family_tx_descriptor(hal,storage,buffer,60,64,&tx)&&MS(d->ctl18,AR_ChainSel0)==7);
        ath_family_profiles(hal,&data);
        assert(data.chainReductions==1);
        struct AthFamilyQueueSnapshot snapshot={0};
        assert(!ath_family_queue_snapshot(hal,4,&snapshot));
        fixture.regs[AR_TSF_L32/4]=450000;
        assert(ath_family_queue_snapshot(hal,2,&snapshot));
        const unsigned reads=fixture.reads;
        fixture.invalidReadRegister=AR_Q_TXD;fixture.invalidReads=1;
        snapshot.status=99;
        assert(!ath_family_queue_snapshot(hal,2,&snapshot)&&snapshot.status==99&&fixture.reads==reads+3);
        assert(ath_family_cold_stop(hal));
        ath_family_destroy(hal);
    }
    for(unsigned j=0;j<4;++j){
        const struct Chip chip=chips[j==3?4:14];
        struct AthFamilyHAL *hal=create(chip,false);
        struct AthFamilyBoard board;
        ath_family_aspm(hal,j!=1,0);
        ath_family_kiwi(hal,j!=0,true);
        assert(!attach(hal,chip,&board));
        struct AthFamilyProfiles data;
        ath_family_profiles(hal,&data);
        assert(!data.iniChecks&&data.clkreq==(j==2));
        assert(fixture.serdesWord==(j==1?0:j==2?0xc01dcffcU:0xc01dcffdU));
        assert(ath_family_cold_stop(hal));
        assert(ath_family_wake(hal));
        fixture.owned=true;
        assert(!ath_family_sleep(hal));
        fixture.owned=false;
        assert(ath_family_sleep(hal));
        ath_family_profiles(hal,&data);
        assert(data.awow==(j==0||j==2));
        if(data.awow)assert(fixture.serdesWord==0xc01ddffdU&&data.awowEntries==1);
        ath_family_kiwi(hal,false,false);
        ath_family_aspm(hal,false,0);
        assert(ath_family_wake(hal));
        ath_family_profiles(hal,&data);
        assert(!data.awow&&!data.clkreq&&fixture.serdesWord==(j==1?0:0xc01dcffdU));
        assert(ath_family_cold_stop(hal));
        ath_family_destroy(hal);
    }
    puts("b5: Osprey 21 checkpoints x 4 modes, descriptor chains, DMA reads and Kiwi CLKREQ passed");
}
int main(void)
{
    testWatchdog();beta5Profiles();
    {
        static struct ath_hw orphan;
        orphan.cal_list_curr=&orphan.iq_caldata;
        ar9002_hw_attach_calib_ops(&orphan);
        orphan.iq_caldata.calState=CAL_RUNNING;
        assert(ath9k_hw_ops(&orphan)->calibrate(&orphan,NULL,3,false)==-EINVAL);
        orphan.iq_caldata.calState=CAL_WAITING;
        assert(ath9k_hw_ops(&orphan)->calibrate(&orphan,NULL,3,true)==-EINVAL);
        puts("b2: missing AR9002 calibration state rejected before MMIO");
    }
    test_radio_policy();
    checkOptionalFeatures();
    for(unsigned i=0;i<ARRAY_SIZE(chips);++i)checkChip(chips[i]);
    for(unsigned i=0;i<ARRAY_SIZE(chips);++i)
        if(dualBand(chips[i]))check5GHz(chips[i],chips[i].product==0x0029);
    struct Chip newer=chips[11];
    checkAR9565Board(newer);
    checkAR9565IQ(newer);
    for(uint8_t revision=0;revision<2;++revision){
        struct Chip revisionChip=newer;
        revisionChip.revision=revision;
        checkChip(revisionChip);
    }
    struct AthFamilyBoard board;
    checkAR9485Polling(chips[8]);
    const struct Chip ar9485=chips[8];
    const uint16_t variants[][2]={{0x1a3b,0x2086},{0x1a3b,0x1237},{0x1a3b,0x2126},
        {0x1a3b,0x126a},{0x1a3b,0x2152},{0x105b,0xe075},{0x11ad,0x6627}};
    for(unsigned i=0;i<ARRAY_SIZE(variants);++i){
        struct AthFamilyHAL *dev=create(ar9485,false);
        assert(!ath_family_attach(dev,0x168c,ar9485.product,variants[i][0],variants[i][1],
                                  ar9485.version,1,1,true,&board));
        assert(board.cusRX==(i<6));
        ath_family_destroy(dev);
    }
    struct AthFamilyHAL *pll=create(ar9485,false);
    assert(!ath_family_attach(pll,0x168c,0x0032,0x11ad,0x6627,ar9485.version,1,1,true,&board)&&!board.pllPowerSave);
    ath_family_destroy(pll);
    pll=create(ar9485,false);
    assert(!ath_family_attach(pll,0x168c,0x0032,0x144f,0x1000,ar9485.version,1,1,true,&board)&&board.pllPowerSave);
    ath_family_destroy(pll);
    checkIRQ(chips[5]); // Legacy IRQ registers.
    checkIRQ(chips[8]); // EDMA AR9485.
    struct AthFamilyHAL *radio=create(newer,false);
    struct Chip wrong=newer;
    wrong.revision=3;
    assert(attach(radio,wrong,&board)==-ENODEV&&!fixture.writes);
    ath_family_destroy(radio);
    radio=create(newer,true);
    assert(attach(radio,newer,&board)<0);
    assert(!strcmp(ath_family_calibration_storage(radio),"unvalidated")&&!fixture.hostResetsWithBME);
    ath_family_destroy(radio);
    struct Chip old=chips[5];
    radio=create(old,false);
    fixture.eeprom[AR5416_EEP4K_START_LOC+1]^=1;
    assert(attach(radio,old,&board)<0);
    ath_family_destroy(radio);
    radio=create(old,false);
    struct ar5416_eeprom_4k invalid;
    memcpy(&invalid,fixture.eeprom+AR5416_EEP4K_START_LOC,sizeof(invalid));
    invalid.baseEepHeader.checksum=0;
    invalid.modalHeader.xpdGain=0;
    loadLegacyEEPROM(AR5416_EEP4K_START_LOC,&invalid,sizeof(invalid));
    assert(attach(radio,old,&board)==-EINVAL);
    ath_family_destroy(radio);
    radio=create(old,false);
    assert(!attach(radio,old,&board));
    assert(!ath_family_tune(radio,2412,false,0,0xe0,20,statusRing));
    fixture.owned=true;fixture.stuck=1U;
    assert(ath_family_rx_start(radio,descriptor,false));
    assert(!ath_family_dma_stop(radio)&&!ath_family_cold_stop(radio));
    fixture.owned=false;
    assert(ath_family_cold_stop(radio));
    fixture.rejectWrite=AR_IER;
    assert(ath_family_tune(radio,2412,false,0,0xe0,20,statusRing)<0);
    assert(ath_family_last_failed_register(radio)==AR_IER);
    ath_family_destroy(radio);
    puts("Multi-family guards: invalid SREV, truncated OTP, EEPROM checksum/PDADC, RXD stall and MMIO fault passed");
    return 0;
}

#endif
