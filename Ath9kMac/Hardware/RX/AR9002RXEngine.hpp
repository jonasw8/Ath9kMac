#pragma once
#include "AR9002LegacyRX.hpp"
#include "AR9002PassiveRXGate.hpp"

// AR9287 legacy RX only. Register definitions/order follow Linux ath9k
// mac.c, ar9002_mac.c, hw.c and reg.h (see docs/PASSIVE_RX.md).
// OS code owns mappings, interrupt delivery and descriptor synchronisation.
namespace Ath9k { namespace AR9002RXEngine {
constexpr uint32_t kIER=0x0024, kIMR=0x00a0, kISR=0x0080;
constexpr uint32_t kSyncCause=0x4028, kSyncEnable=0x402c, kSyncMask=0x4034;
constexpr uint32_t kAsyncCause=0x4038, kAsyncEnable=0x403c, kAsyncMask=0x4030;
// AR9287 uses the legacy MAC/HIF IRQ bank, even with a PCI MSI vector.
// AR9300 priority registers (0x40c4/c8/cc/d4) do not belong to this profile.
constexpr uint32_t kMSI=0x4094;
constexpr uint32_t kRXInterrupts=0x00000037; // RXOK, RXDESC, RXERR, RXEOL, RXORN
constexpr uint32_t kTXInterrupts=0x000005c0; // TXOK, TXDESC, TXERR, TXEOL
constexpr uint32_t kSyncErrors=0x00023f60;
constexpr uint32_t kRXGuard=AR9002LegacyRX::kDiagRxDisable|AR9002LegacyRX::kDiagRxAbort;
constexpr uint32_t kNoACKCTS=0x00000006;
constexpr uint32_t kSoftwareCrypto=0x00000018; // AR_DIAG_ENCRYPT_DIS | AR_DIAG_DECRYPT_DIS
constexpr uint32_t kPHYActive=0x981c;
struct Bus {
    void *ctx=nullptr;
    bool (*read32)(void *,uint32_t,uint32_t *)=nullptr;
    bool (*write32)(void *,uint32_t,uint32_t)=nullptr;
    bool (*busMaster)(void *,bool)=nullptr; // must verify physical PCI command
    void (*delayUs)(void *,uint32_t)=nullptr;
};
struct State {
    bool touched=false, busMasterAttempted=false, rxAttempted=false, running=false;
    bool stopped=false, dmaIdle=false, pcuIdle=false, busMasterOff=false;
    bool interruptsOff=false, msi=false, msi64=false;
    bool station=false;
    bool ackEnabled=false,hardwareDecrypt=false;
    uint32_t txQueues=0;
    uint32_t msiValue=0, failedOffset=0, lastISR=0, syncCause=0;
    uint32_t stopCommand=0, stopObservation=0, stopDMAStatus=0;
    bool failure=false;
    const char *stage="not-started", *failedStage="none", *failedOperation="none";
    uint32_t failedObserved=0, failedExpected=0, failedMask=0;
    bool failedObservedValid=false, failedExpectedValid=false, failedDuringStop=false;
    bool stopping=false;
    bool resetRequired=false;
    uint32_t startCommand=0, startDiag=0, startIER=0, lastMSI=0;
    bool stopCommandValid=false, stopObservationValid=false, stopDMAStatusValid=false;
    uint32_t lastAsyncCause=0, lastSyncCause=0, observedISR=0;
};
inline void fail(State &s,uint32_t offset,const char *operation,
                 uint32_t observed=0,bool observedValid=false,
                 uint32_t expected=0,bool expectedValid=false,uint32_t mask=0xffffffffU) {
    if (s.failure) return; // preserve primary evidence across cleanup
    s.failure=true;s.failedOffset=offset;s.failedStage=s.stage;s.failedOperation=operation;
    s.failedObserved=observed;s.failedObservedValid=observedValid;
    s.failedExpected=expected;s.failedExpectedValid=expectedValid;s.failedMask=mask;
    s.failedDuringStop=s.stopping;
}
inline bool read(const Bus &b,uint32_t r,uint32_t &v) {
    return b.read32 && b.read32(b.ctx,r,&v) && v!=0xffffffffU &&
        v!=0xdeadbeefU && v!=0xbaadf00dU && v!=0xfeeefeeeU;
}
inline bool read(const Bus &b,uint32_t r,uint32_t &v,State &s) {
    if (!b.read32 || !b.read32(b.ctx,r,&v)) {fail(s,r,"read");return false;}
    if (v==0xffffffffU || v==0xdeadbeefU || v==0xbaadf00dU || v==0xfeeefeeeU) {
        fail(s,r,"poison-read",v,true);return false;
    }
    return true;
}
inline bool expect(const Bus &b,uint32_t r,uint32_t expected,uint32_t mask,State &s,
                   uint32_t *observed=nullptr) {
    uint32_t v=0;
    if (!read(b,r,v,s)) return false;
    if (observed) *observed=v;
    if ((v&mask)==(expected&mask)) return true;
    fail(s,r,"readback",v,true,expected,true,mask);return false;
}
inline bool write(const Bus &b,uint32_t r,uint32_t v,State &s) {
    if (b.write32 && b.write32(b.ctx,r,v)) return true;
    fail(s,r,"write",0,false,v,true);return false;
}
inline bool rmw(const Bus &b,uint32_t r,uint32_t clear,uint32_t set,State &s) {
    uint32_t v=0;
    if (!read(b,r,v,s)) return false;
    return write(b,r,(v&~clear)|set,s);
}
inline bool mask(const Bus &b,State &s) {
    s.stage="mask-interrupts";
    // Keep all cleanup attempts independent; one failed access must not
    // prevent masking another interrupt domain or clearing Bus Master.
    bool ok=write(b,kIER,0,s);
    ok=write(b,kAsyncEnable,0,s)&&ok; ok=write(b,kSyncEnable,0,s)&&ok;
    ok=write(b,kAsyncMask,0,s)&&ok; ok=write(b,kSyncMask,0,s)&&ok;
    bool verified=true;
    // Only the five documented legacy domains. Do not read or write an
    // AR9003-only bank, or classify its nonzero readback as a live DMA fault.
    const uint32_t domains[]={kIER,kAsyncEnable,kSyncEnable,kAsyncMask,kSyncMask};
    for (auto r:domains) {
        if (!expect(b,r,0,0xffffffffU,s)) verified=false;
    }
    s.interruptsOff=ok&&verified; return s.interruptsOff;
}
inline bool enable(const Bus &b,State &s) {
    s.stage="enable-interrupts";
    if (!write(b,kAsyncEnable,2,s)||!write(b,kAsyncMask,2,s)||
        !write(b,kSyncEnable,kSyncErrors,s)||!write(b,kSyncMask,kSyncErrors,s)||
        !write(b,kIER,1,s)) return false;
    if (s.msi) {
        s.stage="rearm-legacy-msi";
        bool enabled=false;
        for (unsigned i=0;i<200;++i) {
            if (!write(b,kMSI,(s.msiValue|1U)&(s.msi64?0xffa0c9ffU:0xffa0c1ffU),s)) return false;
            if (!read(b,kMSI,s.lastMSI,s)) return false;
            if (s.lastMSI&1U) {enabled=true;break;}
        }
        if (!enabled) {fail(s,kMSI,"msi-enable-timeout",s.lastMSI,true,1,true,1);return false;}
    }
    if (!expect(b,kIER,1,0xffffffffU,s,&s.startIER)) return false;
    s.interruptsOff=false;return true;
}
inline bool start(const Bus &b,const AR9002PassiveRXGate::Conditions &pre,
                  uint32_t descriptorDMA,bool msi,bool msi64,State &s,bool pollingOnly=false,
                  bool station=false,bool autoACK=true) {
    if (s.touched) return false;
    s.stage="rx-preconditions";
    if (!b.read32 || !b.write32 || !b.busMaster || !b.delayUs) {
        fail(s,0,"invalid-bus");return false;
    }
    if (!descriptorDMA || (descriptorDMA&3U)) {fail(s,0,"invalid-descriptor-address");return false;}
    const auto gate=AR9002PassiveRXGate::evaluate(pre);
    if (gate!=AR9002PassiveRXGate::Blocker::Ready) {
        fail(s,0,AR9002PassiveRXGate::name(gate));return false;
    }
    s.stage="rx-preflight";
    if (!expect(b,0x0840,0,0x3ffU,s) ||
        !expect(b,0x0008,0,AR9002LegacyRX::kRXEnable,s) ||
        !expect(b,kPHYActive,1,1,s)) return false;
    s.touched=true;s.msi=msi;s.msi64=msi64;s.station=station;s.ackEnabled=station&&autoACK;
    if (!mask(b,s)) return false;
    s.stage="inhibit-pcu";
    if (!rmw(b,0x8048,kSoftwareCrypto,kRXGuard|kNoACKCTS|(s.hardwareDecrypt?8U:kSoftwareCrypto),s)) return false;
    s.stage="configure-legacy-mac";
    if (!rmw(b,0x0014,station?0x3fU:0x1fU,0,s)|| // Intel little endian and station mode
        !rmw(b,0x0034,0x17U,5,s)||!write(b,0x8114,0x200,s)||
        !rmw(b,0x8004,0x10070000U,station?0x10080000U:0x00080000U,s)|| // station, software crypto
        !write(b,0x803c,station?0x17:0x10,s)||!write(b,0x810c,0,s)|| // U/B/M + beacon in station mode
        !write(b,0x8040,0xffffffffU,s)||!write(b,0x8044,0xffffffffU,s)||
        !write(b,kIMR,kRXInterrupts|(station?kTXInterrupts:0),s)) return false;
    if (msi) {
        s.stage="prepare-legacy-msi";
        if (!read(b,kMSI,s.msiValue,s)||!write(b,0x005c,0,s)) return false;
        s.msiValue|=0x02000000U; // Linux HW_DBI_WR_EN
    }
    s.stage="clear-interrupt-causes";
    uint32_t isr=0,sync=0;
    if (!read(b,kISR,isr,s)||!read(b,kSyncCause,sync,s)||
        !write(b,kISR,isr,s)||!write(b,kSyncCause,sync,s)) return false;
    s.stage="program-rxdp";
    if (!write(b,AR9002LegacyRX::kRXDP,descriptorDMA,s)) return false;
    s.stage="enable-bus-master";
    s.busMasterAttempted=true;
    if (!b.busMaster(b.ctx,true)) {fail(s,0x0004,"pci-bme-enable",0,false,4,true,4);return false;}
    s.stage="start-rx-dma";
    s.rxAttempted=true; // before a write that may take effect despite failure
    if (!write(b,0x0008,AR9002LegacyRX::kRXEnable,s)||
        !expect(b,0x0008,AR9002LegacyRX::kRXEnable,AR9002LegacyRX::kRXEnable,s,&s.startCommand)||
        (!pollingOnly && !enable(b,s))) return false;
    s.stage="unblock-rx-pcu";
    if (!rmw(b,0x8048,kRXGuard|(s.ackEnabled?kNoACKCTS:0),s.ackEnabled?0:kNoACKCTS,s)||
        !expect(b,0x8048,(s.hardwareDecrypt?8U:kSoftwareCrypto)|(s.ackEnabled?0:kNoACKCTS),kRXGuard|kNoACKCTS|kSoftwareCrypto,s,&s.startDiag)) return false;
    s.stage="receiving";s.running=true;return true;
}
// Called under the workloop gate from either an IRQ or watchdog tick.
// AR9287 is W1C, not AR9003 ISR_RAC. Reading then clearing the sampled bits
// preserves newly arriving different causes. Fatal HIF events end capture.
inline bool acknowledge(const Bus &b,State &s,bool &ours,bool pollMaskedMAC=false) {
    s.stage=pollMaskedMAC?"poll-masked-mac":"acknowledge-interrupt";
    ours=false;uint32_t async=0,sync=0,isr=0;
    s.lastISR=0;
    if (!read(b,kAsyncCause,async,s)||!read(b,kSyncCause,sync,s)) return false;
    s.lastAsyncCause=async;s.lastSyncCause=sync;
    sync&=kSyncErrors;
    if (!(async&2U)&&!sync&&!pollMaskedMAC) return true;
    // Normal IRQ handling samples MAC/HIF while IER is still enabled.
    // A polling fallback may inspect the owned, awake MAC with IER masked.
    if ((async&2U)||pollMaskedMAC) {
        if (!read(b,kISR,isr,s)) return false;
        s.lastISR=isr;s.observedISR|=isr;
        if (s.station && (isr&kTXInterrupts)) {
            uint32_t s0=0,s1=0;
            if (!read(b,0x0084,s0,s)||!read(b,0x0088,s1,s)||
                !write(b,0x0084,s0,s)||!write(b,0x0088,s1,s)) return false;
            s.txQueues|=(s0|s0>>16|s1|s1>>16)&0x3ffU;
            isr&=~kTXInterrupts; // Secondary W1C clears these parent causes.
        }
        if (!write(b,kISR,isr,s)) return false;
        uint32_t flush=0;if (!read(b,kISR,flush,s)) return false;
    }
    ours=(s.lastISR&(kRXInterrupts|(s.station?kTXInterrupts:0)))!=0 || sync!=0;
    s.syncCause|=sync;
    if (sync && !write(b,kSyncCause,sync,s)) return false;
    if (sync) fail(s,kSyncCause,"pci-sync-error",sync,true);
    return sync==0;
}
inline bool claimAndMask(const Bus &b,State &s,bool &ours,bool pollMaskedMAC=false) {
    // Masking IER first can deassert AR_INTR_MAC_IRQ and hide the cause,
    // leaving ISR pending to fire again as soon as MSI/IER is re-enabled.
    if (!acknowledge(b,s,ours,pollMaskedMAC)) return false;
    if (!ours) return true;
    s.stage="mask-after-acknowledge";
    return write(b,kIER,0,s);
}
inline bool stop(const Bus &b,State &s) {
    s.stopping=true;
    s.running=false;
    s.resetRequired=false;
    if (!s.touched) {
        s.stage="stop-unarmed-rx";s.dmaIdle=s.pcuIdle=true;
        s.busMasterOff=b.busMaster&&b.busMaster(b.ctx,false);
        s.stopped=s.busMasterOff;
        if (!s.busMasterOff) fail(s,0x0004,"pci-bme-disable",0,false,0,true,4);
        return s.stopped;
    }
    (void)mask(b,s);
    s.stage="stop-rx-dma";
    (void)rmw(b,0x8048,0,kRXGuard|kNoACKCTS,s);
    // Linux ath_stoprecv(): abort PCU, then setrxfilter(0), then RXD.
    // Close both MAC/PHY filters and zero-length PHY-error DMA before
    // requesting RXD. Readback flushes the posted PCI writes.
    (void)write(b,0x803c,0,s);
    (void)write(b,0x810c,0,s);
    (void)rmw(b,0x0034,0x10,0,s);
    (void)expect(b,0x803c,0,0xffffffffU,s);
    (void)expect(b,0x810c,0,0xffffffffU,s);
    (void)expect(b,0x0034,0,0x10,s);
    // Select DMA observation bus, then issue legacy RXD, as in Linux.
    (void)write(b,0x0058,0x00008100,s);
    (void)write(b,0x0008,AR9002LegacyRX::kRXDisable,s);
    unsigned stuckSamples=0;
    for (unsigned i=0;i<1000;++i) {
        const bool c=s.stopCommandValid=read(b,0x0008,s.stopCommand);
        const bool o=s.stopObservationValid=read(b,0x806c,s.stopObservation);
        const bool d=s.stopDMAStatusValid=read(b,0x00fc,s.stopDMAStatus);
        s.dmaIdle=c&&!(s.stopCommand&AR9002LegacyRX::kRXEnable)&&d&&
            ((s.stopDMAStatus&0x7f0U)!=0x1c0U);
        s.pcuIdle=o&&!(s.stopObservation&0x01f00000U);
        if (s.dmaIdle&&s.pcuIdle) break;
        // Pre-AR9300 Linux special case: two consecutive 0x1c0 DMA
        // observations with RXE still set require a reset, not a longer wait.
        stuckSamples=c&&o&&d&&(s.stopCommand&AR9002LegacyRX::kRXEnable)&&
            (s.stopDMAStatus&0x7f0U)==0x1c0U?stuckSamples+1:0;
        if(stuckSamples>=2){s.resetRequired=true;break;}
        if (b.delayUs) b.delayUs(b.ctx,10);
    }
    // Always attempt physical BME-off even when MMIO or the engine is stuck.
    s.busMasterOff=b.busMaster&&b.busMaster(b.ctx,false);
    if (b.delayUs) b.delayUs(b.ctx,100);
    s.stopped=s.dmaIdle&&s.pcuIdle&&s.busMasterOff&&s.interruptsOff;
    if (!s.dmaIdle) {
        if(s.resetRequired) fail(s,0x00fc,"dma-reset-required",s.stopDMAStatus,true,0,true,0x7f0);
        else if (!s.stopCommandValid) fail(s,0x0008,"read");
        else if (s.stopCommand&AR9002LegacyRX::kRXEnable)
            fail(s,0x0008,"dma-stop-timeout",s.stopCommand,true,0,true,AR9002LegacyRX::kRXEnable);
        else fail(s,0x00fc,s.stopDMAStatusValid?"stuck-dma-state":"read",
                  s.stopDMAStatus,s.stopDMAStatusValid,0,false,0x7f0);
    }
    if (!s.pcuIdle) fail(s,0x806c,s.stopObservationValid?"pcu-stop-timeout":"read",
                         s.stopObservation,s.stopObservationValid,0,true,0x01f00000);
    if (!s.busMasterOff) fail(s,0x0004,"pci-bme-disable",0,false,0,true,4);
    s.stage=s.stopped?"stopped":"stop-unverified";
    return s.stopped;
}
inline bool writable(uint32_t r) {
    const uint32_t regs[]={0x0008,0x000c,0x0014,0x0034,0x0058,0x005c,
        kIER,kIMR,kISR,kSyncCause,kSyncEnable,kSyncMask,kAsyncEnable,kAsyncMask,
        kMSI,0x8004,0x803c,0x810c,0x8114,0x8040,0x8044,0x8048};
    for (auto x:regs) if (r==x) return true;
    return false;
}
// The same RX-only owner may reuse a bank only after a verified stop. The
// caller owns the CPU->device sync and must provide fresh PCI/BME-off gates.
// Do not erase a transport failure or permit retry after an uncertain stop.
inline bool restart(const Bus &b,const AR9002PassiveRXGate::Conditions &pre,
                    uint32_t descriptorDMA,State &s,bool pollingOnly=false) {
    if (!s.touched || !s.stopped || !s.dmaIdle || !s.pcuIdle ||
        !s.busMasterOff || !s.interruptsOff || s.failure) return false;
    State next;next.hardwareDecrypt=s.hardwareDecrypt;
    const bool ok=start(b,pre,descriptorDMA,s.msi,s.msi64,next,pollingOnly,s.station,s.ackEnabled);
    next.observedISR|=s.observedISR;next.syncCause|=s.syncCause;
    s=next;return ok;
}
} }
