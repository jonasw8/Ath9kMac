#pragma once
#include "AR9287INIBulkPlan.hpp"
#include "AR9287LinuxRegisters.hpp"
#include "AR9287ChannelPlan.hpp"
#include "AR9287ChainmaskTest.hpp"
#include "AR9287FullBringup.hpp"
#include "AR9287BoardExecutor.hpp"
#include "AR9287AnalogPlan.hpp"
#include "AR9287OLCPlan.hpp"
#include "AR9002AGCExecutor.hpp"
#include "AR9002PHYCalibrator.hpp"
#include "AR9002Reset.hpp"
#include "AR9002PLL.hpp"
#include "AR9287RFSetup.hpp"
#include "AR9287PowerControl.hpp"
#include "../../RX/AR9002RXPreflight.hpp"

// One-way, explicitly opted-in experimental AR9287 2G HT20 programming.
// No MMIO rollback: Linux INI/analog registers have non-readable state.
// A caller MUST quarantine the device after ANY write (including success),
// reset/power-cycle it before retrying, and never claim calibrated RX here.
// This preparation transport keeps PCI Bus Master off. An explicitly prepared
// RX owner may retain PHY only after successful AGC/NF; that separate owner
// controls the DMA/IRQ lease, live IQ and verified shutdown. TX stays inhibited.
namespace Ath9k { namespace AR9287IntegratedINI {

enum class Stage : uint8_t {
    Preconditions, PLL, PHYSelect, ADDAC, Mode, RXGain, TXGain, Common,
    RXGuard, HT20, Chainmask, OLC, RFMode, CCK, Synth, BoardDigital,
    BoardAnalog, PHY, AGC, PHYOff, Complete, AsyncFIFO, Power, DeltaSlopeSpur, MACTiming
};
enum class Result : uint8_t {
    Blocked, InvalidBus, InvalidBoard, InvalidBAR, ReadFailure,
    PoisonedRead, WriteFailure, RTCOrPHYUnsafe, PHYOffFailure,
    AGCFailure, INIProgrammedNoPHY, PHYProbeCompleteNotCalibrated,
    PHYCalStepsCompleteNotOperational, PHYCalibrationFailure, PHYActiveUnverified,
    PHYCalibrationPending, PHYCalibrationCancelled, RFKillBlocked, PreRXReadyIQDeferred, PreRXReadyPHYActive,
    PHYIQRetryPending
};
struct Bus {
    void *ctx = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*write32)(void *, uint32_t, uint32_t) = nullptr;
    void (*delayUs)(void *, uint32_t) = nullptr;
    uint64_t (*monotonicMs)(void *) = nullptr;
};
struct Preconditions {
    bool ar9287Revision11 = false;
    bool eepromValidated = false;
    bool rtcOn = false;
    bool resetVerified = false;
    bool pllDiagnosticVerified = false;
    bool pciMemoryOnly = false;
    bool rxAndTxMuted = false;
    bool authorizedINI = false;
    bool authorizedPHYProbe = false;
    bool authorizedDeepCalibration = false;
    // Set only when the OS owns a prepared 32-bit mapping and an attached IRQ.
    bool retainPHYForRX = false;
    uint8_t txMask = 0;
    uint8_t rxMask = 0;
    uint64_t barLength = 0;
    uint8_t macRevision = 0;
    uint16_t frequencyMHz = 2412;
    int8_t secondary = 0;
    uint32_t resetGeneration = 1;
    uint8_t passiveCTL = 0xe0;
    bool regulatoryRXAllowed = true;
};
struct Report {
    Result result = Result::Blocked;
    Stage stage = Stage::Preconditions;
    uint32_t failedOffset = 0;
    uint32_t lastAccessOffset = 0;
    bool failureValid = false;
    uint32_t failedExpected = 0;
    size_t iniRows = 0;
    size_t digitalBoardWrites = 0;
    size_t analogWrites = 0;
    uint32_t channelFrequencyMHz = 0;
    uint32_t c968PHYOff = 0;
    uint32_t c968PHYOn = 0;
    bool c968OffValid = false;
    bool c968OnValid = false;
    bool anyWrite = false;
    bool phyWasEnabled = false;
    bool initialPHYOffConfirmed = false;
    bool phyActiveConfirmed = false;
    bool phyOffAttempted = false;
    bool phyOffConfirmed = false;
    bool agcCompleted = false;
    bool nfStarted = false;
    bool nfLoaded = false;
    bool nfComplete = false;
    bool pllSettled = false;
    bool deltaSlopeApplied = false;
    bool spurMitigationApplied = false;
    bool spurSelected = false;
    int16_t spurOffsetMHz = 0;
    bool asyncFIFOApplied = false;
    bool jtagDisabled = false;
    bool rfKillChecked = false;
    bool rfKillBlocked = false;
    bool macTimingApplied = false;
    uint32_t macClockMHz = 0;
    bool powerApplied = false;
    bool closedLoopPower = false;
    AR9287PowerControl::Result powerResult = AR9287PowerControl::Result::UnsupportedMode;
    int8_t powerReference[2] = {};
    uint8_t initialPDADC = 0;
    int8_t temperatureSlope = 0;
    uint8_t powerCTLLimit[3] = {};
    bool powerCTLMatched[3] = {};
    uint8_t powerScaledLimit = 0;
    uint32_t powerWrites = 0;
    bool temperatureWaitingForTX = true;
    bool temperatureCompensationApplied = false;
    int32_t temperatureDelta = 0;
    bool rfChannelPrepared = false;
    bool preparationPassed = false;
    bool iqValid = false;
    bool preRXPreparationPassed = false;
    bool retainPHYForRX = false;
    bool cleanupFailed = false;
    uint32_t cleanupFailedOffset = 0;
    uint32_t iqElapsedMs = 0;
    uint32_t iqLastRaw = 0;
    AR9002PHYCalibrator::AsyncSession asyncIQ;
    bool iqCompleted = false;
    uint32_t iqPolls = 0;
    uint32_t iqChainsCorrected = 0;
    const char *calibrationStage = "not-requested";
    const char *calibrationResult = "not-requested";
    uint32_t agcPolls = 0;
    bool powerCycleRequired = false;
};
inline const char *stageName(Stage stage) {
    switch(stage) {
    case Stage::Preconditions: return "preconditions";
    case Stage::PLL: return "pll";
    case Stage::PHYSelect: return "phy-select";
    case Stage::ADDAC: return "addac";
    case Stage::Mode: return "ini-mode";
    case Stage::RXGain: return "ini-rxgain";
    case Stage::TXGain: return "ini-txgain";
    case Stage::Common: return "ini-common";
    case Stage::RXGuard: return "pcu-rx-guard";
    case Stage::HT20: return "channel-ht20";
    case Stage::Chainmask: return "chainmask";
    case Stage::OLC: return "olc";
    case Stage::RFMode: return "rfmode";
    case Stage::CCK: return "cck";
    case Stage::Synth: return "synth";
    case Stage::BoardDigital: return "board-digital";
    case Stage::BoardAnalog: return "board-analog";
    case Stage::PHY: return "phy-probe";
    case Stage::AGC: return "agc";
    case Stage::PHYOff: return "phy-off";
    case Stage::Complete: return "complete";
    case Stage::AsyncFIFO: return "async-fifo";
    case Stage::Power: return "olpc-power";
    case Stage::DeltaSlopeSpur: return "delta-slope-spur";
    case Stage::MACTiming: return "mac-timing";
    }
    return "unknown";
}
inline const char *resultName(Result r) {
    switch(r) {
    case Result::Blocked: return "blocked-preconditions";
    case Result::InvalidBus: return "invalid-bus";
    case Result::InvalidBoard: return "invalid-eeprom-board-plan";
    case Result::InvalidBAR: return "invalid-bar0";
    case Result::ReadFailure: return "register-read-failure";
    case Result::PoisonedRead: return "poisoned-mmio-read";
    case Result::WriteFailure: return "mmio-write-failure-power-cycle";
    case Result::RTCOrPHYUnsafe: return "rtc-or-phy-state-unsafe";
    case Result::PHYOffFailure: return "phy-could-not-be-disabled";
    case Result::AGCFailure: return "agc-failed-or-timed-out";
    case Result::INIProgrammedNoPHY: return "ini-rf-programmed-phy-off-not-calibrated";
    case Result::PHYProbeCompleteNotCalibrated: return "phy-agc-probed-not-fully-calibrated";
    case Result::PHYCalStepsCompleteNotOperational: return "phy-rf-agc-iq-nf-validated-phy-off";
    case Result::PHYCalibrationFailure: return "phy-calibration-failed-needs-reset";
    case Result::PHYActiveUnverified: return "phy-active-unverified-needs-reset";
    case Result::PHYCalibrationPending: return "phy-initial-calibration-pending-timer";
    case Result::PHYCalibrationCancelled: return "phy-iq-cancelled-phy-off";
    case Result::RFKillBlocked: return "hardware-rfkill-blocked";
    case Result::PreRXReadyPHYActive: return "pre-rx-agc-nf-ready-phy-retained-for-rx";
    case Result::PreRXReadyIQDeferred: return "pre-rx-agc-nf-ready-iq-deferred-phy-off";
    case Result::PHYIQRetryPending: return "phy-iq-retry-pending-phy-off";
    }
    return "unknown";
}
inline bool read(const Bus &bus, uint32_t offset, uint32_t &value, Report &out) {
    out.lastAccessOffset = offset;
    if (!bus.read32(bus.ctx, offset, &value)) {
        out.failureValid = true; out.failedOffset = offset;
        out.result = Result::ReadFailure; return false;
    }
    if (AR9002RXPreflight::suspicious(value)) {
        out.failureValid = true; out.failedOffset = offset;
        out.result = Result::PoisonedRead; return false;
    }
    return true;
}
inline bool write(const Bus &bus, uint32_t offset, uint32_t value, Report &out) {
    out.lastAccessOffset = offset;
    out.anyWrite = true; // bus callback can have side effects even on failure
    out.powerCycleRequired = true;
    if (!bus.write32(bus.ctx, offset, value)) {
        out.failureValid = true; out.failedOffset = offset;
        out.failedExpected = value;
        out.result = Result::WriteFailure; return false;
    }
    return true;
}
inline bool rmw(const Bus &bus, uint32_t offset, uint32_t mask,
                uint32_t bits, Report &out) {
    uint32_t oldValue = 0;
    return read(bus, offset, oldValue, out) &&
           write(bus, offset, (oldValue & ~mask) | (bits & mask), out);
}
inline bool apply(const Bus &bus, const RegisterPlan &p, Report &out) {
    for (size_t i=0;i<p.count;++i) {
        const auto &op=p.entries[i];
        if (op.mask==0xffffffffU) {
            if (!write(bus,op.offset,op.bits,out)) return false;
        } else if (!rmw(bus,op.offset,op.mask,op.bits,out)) return false;
        if (op.delayUs) bus.delayUs(bus.ctx,op.delayUs);
    }
    return true;
}
inline bool phyOff(const Bus &bus, Report &out) {
    out.stage=Stage::PHYOff; out.phyOffAttempted=true;
    out.anyWrite=out.powerCycleRequired=true;
    out.lastAccessOffset=AR9287ChannelPlan::kPHYActive;
    uint32_t raw=1;
    if (!bus.write32(bus.ctx,AR9287ChannelPlan::kPHYActive,0U) ||
        !bus.read32(bus.ctx,AR9287ChannelPlan::kPHYActive,&raw) || raw!=0U) {
        // Preserve the primary failedOffset/calibrationResult separately.
        out.cleanupFailed=true; out.cleanupFailedOffset=AR9287ChannelPlan::kPHYActive;
        out.result=Result::PHYOffFailure;
        return false;
    }
    out.phyOffConfirmed=true; return true;
}
inline void calibrationReport(Report &out) {
    const auto &r=out.asyncIQ.report;
    out.agcCompleted=r.agcCompleted; out.agcPolls=r.agcPolls;
    out.nfStarted=r.nfStarted; out.nfLoaded=r.nfLoaded; out.nfComplete=r.nfComplete;
    out.iqCompleted=r.iqCompleted; out.iqPolls=r.iqPolls; out.iqElapsedMs=r.iqElapsedMs;
    out.iqValid=r.iqValid;
    out.iqLastRaw=r.iqLastRaw; out.iqChainsCorrected=r.correctedChains;
    out.calibrationStage=AR9002PHYCalibrator::stageName(r.stage);
    out.calibrationResult=AR9002PHYCalibrator::resultName(r.result);
    if (r.failureValid) {out.failureValid=true;out.failedOffset=r.failureOffset;}
    if (r.cleanupFailed) {out.cleanupFailed=true;out.cleanupFailedOffset=AR9002PHYCalibrator::kTiming4;}
}
// Caller-owned preparation workspace; the kernel adapter allocates this
// on the heap before granting the write lease. Timers retain only Report.
struct Workspace {
    AR9287BoardValues::Plan board;
    AR9287AnalogPlan::Plan analog;
    AR9287RFSetup::Plan rf;
    AR9287PowerControl::Plan power;
    RegisterPlan scratch;
};
// One serialized preparation attempt. The decoded EEPROM is mandatory; the
// executor builds its own plans instead of trusting caller readiness flags.
inline Result run(const Bus &bus, const Preconditions &pre,
                  const AR9287Calibration::Decoded &cal, Report &out,Workspace &workspace) {
    out=Report();
    const ChannelSpec channel{uint8_t((pre.frequencyMHz-2407U)/5U),pre.secondary};
    if(!channel.valid2GHz()||channel.controlMHz()!=pre.frequencyMHz)return out.result;
    out.retainPHYForRX=pre.retainPHYForRX && pre.authorizedDeepCalibration;
    if (!pre.ar9287Revision11 || !pre.macRevision || !pre.eepromValidated || !pre.rtcOn ||
        !pre.resetVerified || !pre.pllDiagnosticVerified || !pre.pciMemoryOnly ||
        !pre.rxAndTxMuted || !pre.authorizedINI || !pre.resetGeneration || !pre.regulatoryRXAllowed ||
        (pre.passiveCTL!=0x10U&&pre.passiveCTL!=0x30U&&pre.passiveCTL!=0x40U&&pre.passiveCTL!=0xe0U) ||
        (pre.authorizedDeepCalibration && !pre.authorizedPHYProbe) ||
        (pre.txMask!=1&&pre.txMask!=3) || (pre.rxMask!=1&&pre.rxMask!=3) || cal.txMask!=pre.txMask || cal.rxMask!=pre.rxMask ||
        !(cal.opCapFlags & 2U) || (cal.opCapFlags & 0x20U))
        return out.result;
    if (!bus.ctx || !bus.read32 || !bus.write32 || !bus.delayUs ||
        (pre.authorizedDeepCalibration && !bus.monotonicMs)) return out.result=Result::InvalidBus;
    if (pre.barLength<AR9287INIBulkPlan::kMinimumBARBytes) return out.result=Result::InvalidBAR;
    auto &board=workspace.board;auto &analog=workspace.analog;auto &rf=workspace.rf;
    auto &power=workspace.power;auto &scratch=workspace.scratch;
    AR9287PowerControl::Policy passivePower;
    passivePower.cfgCtl=pre.passiveCTL;passivePower.secondary=pre.secondary;
    out.powerResult=AR9287PowerControl::prepare(cal,pre.frequencyMHz,passivePower,power);
    if (out.powerResult!=AR9287PowerControl::Result::OK ||
        AR9287BoardValues::prepare(cal,board,channel.wide())!=AR9287BoardValues::Result::OK ||
        !AR9287AnalogPlan::prepare(cal,true,analog) ||
        !AR9287RFSetup::prepare(cal,pre.frequencyMHz,rf,pre.secondary) ||
        !AR9287RFSetup::prepareAsyncFIFO(pre.macRevision,scratch)) return out.result=Result::InvalidBoard;
    out.initialPDADC=power.initialPDADC; out.temperatureSlope=power.temperatureSlope;
    out.closedLoopPower=power.closedLoop;
    out.powerScaledLimit=power.scaledLimit;
    for (unsigned i=0;i<2;++i) out.powerReference[i]=power.referencePower[i];
    for (unsigned i=0;i<3;++i) {
        out.powerCTLLimit[i]=power.ctlLimit[i]; out.powerCTLMatched[i]=power.ctlMatched[i];
    }
    uint32_t rtc=0,phy=0,diag=0;
    if (!read(bus,AR9002Reset::kRTCStatus,rtc,out) ||
        !read(bus,AR9287ChannelPlan::kPHYActive,phy,out)) return out.result;
    if (AR9002Reset::stateBits(rtc)!=AR9002Reset::kRTCStatusOn || phy!=0) {
        out.failureValid=true; out.failedOffset=phy ? AR9287ChannelPlan::kPHYActive : AR9002Reset::kRTCStatus;
        return out.result=Result::RTCOrPHYUnsafe;
    }
    out.initialPHYOffConfirmed=true;
    out.stage=Stage::PLL;
    if (!write(bus,AR9002Reset::kRTCPLLControl,AR9002Reset::kPll2G20,out)) return out.result;
    bus.delayUs(bus.ctx,AR9002PLL::kSettleUs); // mandatory BEFORE derived-clock selection
    out.pllSettled=true;
    if (!write(bus,AR9002PLL::kRTCSleepClock,AR9002PLL::kForceDerivedClock,out)) return out.result;
    uint32_t pll=0,clock=0;
    if (!read(bus,AR9002Reset::kRTCPLLControl,pll,out) ||
        !read(bus,AR9002PLL::kRTCSleepClock,clock,out)) return out.result;
    if (pll!=AR9002Reset::kPll2G20 || clock!=AR9002PLL::kForceDerivedClock) {
        out.failureValid=true; out.failedOffset=pll!=AR9002Reset::kPll2G20 ?
            AR9002Reset::kRTCPLLControl : AR9002PLL::kRTCSleepClock;
        return out.result=Result::RTCOrPHYUnsafe;
    }
    out.stage=Stage::AsyncFIFO;
    if (!rmw(bus,0x4054U,0x00020000U,0x00020000U,out)) return out.result;
    out.jtagDisabled=true;
    if (!apply(bus,scratch,out)) return out.result;
    out.asyncFIFOApplied=pre.macRevision>=3;
    out.stage=Stage::PHYSelect;
    if (!write(bus,AR9287FullBringup::kPHYSelect,AR9287FullBringup::kPHYSelectValue,out)) return out.result;
    out.stage=Stage::ADDAC;
    if (!write(bus,AR9287FullBringup::kADCSerial,AR9287FullBringup::kADCExternal,out) ||
        !write(bus,AR9287FullBringup::kADCSerial,AR9287FullBringup::kADCInternal,out)) return out.result;
    for (size_t i=0;i<AR9287INIBulkPlan::kProcessINIEntryCount;++i) {
        const auto row=AR9287INIBulkPlan::at(i,channel.wide());
        switch(row.segment) {
        case AR9287INIBulkPlan::Segment::Mode: out.stage=Stage::Mode; break;
        case AR9287INIBulkPlan::Segment::RXGain: out.stage=Stage::RXGain; break;
        case AR9287INIBulkPlan::Segment::TXGain: out.stage=Stage::TXGain; break;
        case AR9287INIBulkPlan::Segment::Common: out.stage=Stage::Common; break;
        case AR9287INIBulkPlan::Segment::CCKNormal: return out.result=Result::InvalidBoard;
        }
        if (!write(bus,row.offset,row.value,out)) return out.result;
        ++out.iniRows;
        if (row.offset>=0x7800U && row.offset<0x78a0U) bus.delayUs(bus.ctx,100);
        if ((i&63U)==63U) bus.delayUs(bus.ctx,1);
    }
    out.stage=Stage::RXGuard;
    uint32_t pcu=0;
    if (!read(bus,AR9287LinuxRegisters::kDiagSW,diag,out) ||
        !read(bus,AR9287LinuxRegisters::kPCUMiscMode2,pcu,out)) return out.result;
    if (!write(bus,AR9287LinuxRegisters::kDiagSW,AR9287LinuxRegisters::overrideDiagSW(diag),out) ||
        !write(bus,AR9287LinuxRegisters::kPCUMiscMode2,AR9287LinuxRegisters::overridePCU(pcu),out)) return out.result;
    out.stage=Stage::HT20;
    uint32_t turbo=0;
    if (!read(bus,AR9287LinuxRegisters::kPHYTURBO,turbo,out) ||
        !write(bus,AR9287LinuxRegisters::kPHYTURBO,AR9287LinuxRegisters::channelHT20(turbo,pre.secondary),out) ||
        !write(bus,AR9287LinuxRegisters::k2040Mode,channel.wide()?1U:0U,out) ||
        !write(bus,AR9287LinuxRegisters::kGTXTO,25U<<16,out) ||
        !write(bus,AR9287LinuxRegisters::kCST,15U<<16,out)) return out.result;
    out.stage=Stage::Chainmask;
    for (size_t i=0;i<AR9287ChainmaskTest::kRegisterCount;++i)
        if (!write(bus,AR9287ChainmaskTest::kOffsets[i],i==2?pre.txMask:pre.rxMask,out)) return out.result;
    if(!power.closedLoop){
        out.stage=Stage::OLC;
        if (!rmw(bus,AR9287OLCPlan::kPowerControl9,AR9287OLCPlan::kDCRemoval,AR9287OLCPlan::kDCRemoval,out)) return out.result;
        const auto &txpc=analog.entries[3];
        if (!rmw(bus,txpc.offset,txpc.mask,txpc.bits,out)) return out.result;
        ++out.analogWrites;
        bus.delayUs(bus.ctx,AR9287AnalogPlan::kAnalogDelayUs);
        bus.delayUs(bus.ctx,100); // ar9002_olc_init's extra temperature-sense settle
    }
    out.stage=Stage::Power;
    if (!apply(bus,power.registers,out)) return out.result;
    out.powerWrites=uint32_t(power.registers.count);
    if(power.closedLoop){
        for(unsigned chain=0;chain<(pre.txMask==1?1U:2U);++chain)for(unsigned i=0;i<AR9287PowerControl::kPDADCWords;++i){
            const auto offset=AR9287PowerControl::kPDADCTable+chain*AR9287PowerControl::kPDADCChainStride+4U*i;
            if(!write(bus,offset,power.pdadc[chain][i],out))return out.result;
            ++out.powerWrites;
        }
    }
    out.powerApplied=true;
    out.stage=Stage::RFMode;
    if (!write(bus,AR9287LinuxRegisters::kPHYMode,AR9287LinuxRegisters::ar9287RFMode2GHz(),out)) return out.result;
    out.stage=Stage::DeltaSlopeSpur;
    if (!apply(bus,rf.registers,out)) return out.result;
    out.deltaSlopeApplied=out.spurMitigationApplied=true;
    out.spurSelected=rf.spurSelected; out.spurOffsetMHz=rf.spurOffsetMHz;
    out.stage=Stage::BoardDigital;
    for (size_t i=0;i<board.count;++i) {
        const auto &op=board.entries[i];
        if (!rmw(bus,op.offset,op.mask,op.field,out)) return out.result;
        ++out.digitalBoardWrites;
    }
    out.stage=Stage::BoardAnalog;
    for (unsigned i=0;i<3;++i) {
        const auto &op=analog.entries[i];
        if (!rmw(bus,op.offset,op.mask,op.bits,out)) return out.result;
        ++out.analogWrites; bus.delayUs(bus.ctx,AR9287AnalogPlan::kAnalogDelayUs);
    }
    out.stage=Stage::CCK;
    for (size_t i=AR9287INIBulkPlan::kProcessINIEntryCount;i<AR9287INIBulkPlan::kTotalCount;++i) {
        const auto row=AR9287INIBulkPlan::at(i,channel.wide());
        if (!write(bus,row.offset,row.value,out)) return out.result;
        ++out.iniRows;
    }
    out.stage=Stage::Synth;
    uint32_t synth=0;
    if (!read(bus,AR9287ChannelPlan::kSynthControl,synth,out) ||
        !write(bus,AR9287ChannelPlan::kSynthControl,(synth&0xc0000000U)|
            AR9287ChannelPlan::synthLow30(channel.centerMHz()),out)) return out.result;
    out.channelFrequencyMHz=pre.frequencyMHz;
    out.stage=Stage::MACTiming;
    uint32_t usec=0,eifs=0;
    if (!read(bus,0x801cU,usec,out) || !read(bus,0x10b0U,eifs,out) ||
        !AR9287RFSetup::prepareMAC(pre.macRevision,usec,eifs,scratch,channel.wide()) ||
        !apply(bus,scratch,out)) return out.result;
    out.macTimingApplied=true; out.macClockMHz=AR9287RFSetup::clockMHz(pre.macRevision,channel.wide());
    out.rfChannelPrepared=out.pllSettled && out.jtagDisabled && out.powerApplied && out.deltaSlopeApplied &&
        out.spurMitigationApplied && out.macTimingApplied &&
        out.digitalBoardWrites==16 && out.analogWrites==analog.count && out.iniRows==714;
    out.c968OffValid=read(bus,0xc968U,out.c968PHYOff,out);
    if (!out.c968OffValid || !read(bus,AR9287ChannelPlan::kPHYActive,phy,out)) return out.result;
    if (phy!=0 || !out.rfChannelPrepared) return out.result=Result::RTCOrPHYUnsafe;
    if (!pre.authorizedPHYProbe) {out.stage=Stage::Complete;return out.result=Result::INIProgrammedNoPHY;}
    if (cal.rfSilent & 1U) {
        const unsigned gpio=(cal.rfSilent & 0x1cU)>>2;
        uint32_t pins=0;
        if (!rmw(bus,0x404cU,3U<<(gpio*2U),0U,out) || !read(bus,0x4048U,pins,out)) return out.result;
        out.rfKillChecked=true;
        out.rfKillBlocked=bool((pins>>(11U+gpio))&1U)==bool(cal.rfSilent&2U);
        if (out.rfKillBlocked) return out.result=Result::RFKillBlocked;
    }
    out.stage=Stage::PHY;
    if (!write(bus,AR9287ChannelPlan::kPHYActive,1U,out)) {
        (void)phyOff(bus,out); return out.result;
    }
    out.phyWasEnabled=true;
    if (!read(bus,AR9287ChannelPlan::kPHYActive,phy,out) || (phy&1U)==0) {
        out.failureValid=true; out.failedOffset=AR9287ChannelPlan::kPHYActive;
        out.result=Result::PHYActiveUnverified; (void)phyOff(bus,out); return out.result;
    }
    out.phyActiveConfirmed=true;
    uint32_t rxDelay=0;
    if (!read(bus,AR9287FullBringup::kPHYRXDelay,rxDelay,out)) {(void)phyOff(bus,out);return out.result;}
    bus.delayUs(bus.ctx,AR9287FullBringup::phyProbeDelayUs(rxDelay));
    out.c968OnValid=read(bus,0xc968U,out.c968PHYOn,out);
    if (!out.c968OnValid) {(void)phyOff(bus,out);return out.result;}
    out.stage=Stage::AGC;
    if (pre.authorizedDeepCalibration) {
        const AR9002PHYCalibrator::Bus cb{bus.ctx,bus.read32,bus.write32,bus.delayUs,bus.monotonicMs};
        AR9002PHYCalibrator::Preconditions cp;
        cp.ar9287HT20=true; cp.rfChannelBoardApplied=out.rfChannelPrepared;
        cp.phyActiveConfirmed=out.phyActiveConfirmed; cp.txDisabled=pre.rxAndTxMuted;
        cp.pciBusMasterDisabled=pre.pciMemoryOnly; cp.explicitlyAuthorized=pre.authorizedDeepCalibration;
        cp.rxMask=pre.rxMask;cp.ht40=channel.wide();cp.frequencyMHz=pre.frequencyMHz; cp.resetGeneration=pre.resetGeneration;
        const auto progress=AR9002PHYCalibrator::begin(cb,cp,out.asyncIQ);
        calibrationReport(out);
        if (progress==AR9002PHYCalibrator::AsyncResult::Pending) {
            out.calibrationResult="nf-pending-iq-deferred";return out.result=Result::PHYCalibrationPending;
        }
        out.result=Result::PHYCalibrationFailure; (void)phyOff(bus,out); return out.result;
    }
    AR9002AGCExecutor::Preconditions ap;
    ap.fullRFAndBoard=out.rfChannelPrepared; ap.synthAndPHYConfigured=out.phyActiveConfirmed;
    ap.txMuted=pre.rxAndTxMuted; ap.busMasterDisabled=pre.pciMemoryOnly; ap.userAuthorized=pre.authorizedPHYProbe;
    const AR9002AGCExecutor::Bus ab{bus.ctx,bus.read32,bus.write32,bus.delayUs};
    AR9002AGCExecutor::Report ar;
    const auto status=AR9002AGCExecutor::run(ab,ap,ar);
    out.agcPolls=ar.polls; out.agcCompleted=status==AR9002AGCExecutor::Result::AGCCompleteOnly;
    out.calibrationStage="agc"; out.calibrationResult=AR9002AGCExecutor::name(status);
    if (!out.agcCompleted) {out.failureValid=true;out.failedOffset=AR9002CalibrationPlan::kAGCControl;out.result=Result::AGCFailure;}
    if (!phyOff(bus,out)) return out.result;
    if (!out.agcCompleted) return out.result;
    out.stage=Stage::Complete;return out.result=Result::PHYProbeCompleteNotCalibrated;
}
inline Result pollCalibration(const Bus &bus, Report &out) {
    if (out.result!=Result::PHYCalibrationPending || !out.asyncIQ.pending) return out.result;
    const AR9002PHYCalibrator::Bus cb{bus.ctx,bus.read32,bus.write32,bus.delayUs,bus.monotonicMs};
    const auto progress=AR9002PHYCalibrator::poll(cb,out.asyncIQ);
    calibrationReport(out);
    if (progress==AR9002PHYCalibrator::AsyncResult::Pending) {
        out.calibrationResult=out.asyncIQ.report.iqDeferredUntilRX ? "nf-pending-iq-deferred" :
            (out.iqCompleted ? "nf-pending" : "iq-nf-pending");
        return out.result;
    }
    if (progress!=AR9002PHYCalibrator::AsyncResult::Complete) out.result=Result::PHYCalibrationFailure;
    if (progress==AR9002PHYCalibrator::AsyncResult::Complete && out.iqCompleted && !out.closedLoopPower) {
        RegisterPlan compensation;
        uint32_t average=0;
        if (!read(bus,0xa264U,average,out) ||
            !AR9287PowerControl::temperature(out.initialPDADC,out.temperatureSlope,average,
                                            compensation,out.temperatureDelta) ||
            !apply(bus,compensation,out)) {
            (void)phyOff(bus,out);
            return out.result;
        }
        out.temperatureWaitingForTX=compensation.count==0;
        out.temperatureCompensationApplied=compensation.count!=0;
    }
    if (progress==AR9002PHYCalibrator::AsyncResult::Complete && out.retainPHYForRX &&
        out.rfChannelPrepared && out.agcCompleted && out.nfComplete &&
        out.asyncIQ.report.iqDeferredUntilRX && !out.failureValid && !out.cleanupFailed) {
        out.preRXPreparationPassed=true;
        out.stage=Stage::Complete;
        return out.result=Result::PreRXReadyPHYActive;
    }
    if (!phyOff(bus,out)) return out.result;
    if (progress==AR9002PHYCalibrator::AsyncResult::Complete) {
        out.preRXPreparationPassed=out.rfChannelPrepared && out.agcCompleted && out.nfComplete &&
            !out.failureValid && !out.cleanupFailed;
        out.preparationPassed=out.rfChannelPrepared && out.agcCompleted && out.iqCompleted &&
            out.nfComplete && out.iqChainsCorrected==(out.asyncIQ.rxMask==1?1U:2U) && !out.failureValid && !out.cleanupFailed;
        out.stage=Stage::Complete;out.result=out.asyncIQ.report.iqDeferredUntilRX ?
            Result::PreRXReadyIQDeferred : Result::PHYCalStepsCompleteNotOperational;
    }
    return out.result;
}
inline Result cancelCalibration(const Bus &bus, Report &out) {
    if (out.result!=Result::PHYCalibrationPending) return out.result;
    const AR9002PHYCalibrator::Bus cb{bus.ctx,bus.read32,bus.write32,bus.delayUs,bus.monotonicMs};
    AR9002PHYCalibrator::abort(cb,out.asyncIQ); calibrationReport(out);
    if (!phyOff(bus,out)) return out.result;
    return out.result=Result::PHYCalibrationCancelled;
}
}} // namespace Ath9k::AR9287IntegratedINI
