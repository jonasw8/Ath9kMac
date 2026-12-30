#pragma once

#include "Families/AR9002/AR9287FullBringup.hpp"
#include "Families/AR9002/AR9287LinuxParity.hpp"
#include "Families/AR9002/AR9287LinuxRegisters.hpp"
#include "Families/AR9002/AR9287IntegratedINI.hpp"
#include "FamilyOps.hpp"

// Portable, OS-independent hardware boundary. The single macOS PCI owner
// supplies checked MMIO and serialized runtime callbacks. The Ethernet
// frontend shares that owner's hardware rather than matching PCI again.
namespace Ath9k {

struct PassiveRXReadiness {
    // A completed register survey cannot satisfy any of these conditions.
    bool radioChannelCalibrated = false;
    bool phyActivated = false;
    bool rxDescriptorsAllocated = false;
    bool rxInterruptInstalled = false;
    bool rxOnlyDMAValidated = false;

    constexpr bool ready() const {
        return radioChannelCalibrated && phyActivated &&
               rxDescriptorsAllocated && rxInterruptInstalled &&
               rxOnlyDMAValidated;
    }
};

class Ath9kHAL {
public:
    static AR9287IntegratedINI::Result prepareAR9287(const FamilyOps &ops,HardwareContext &context,
        const AR9287IntegratedINI::Bus &bus,const AR9287IntegratedINI::Preconditions &pre,
        const AR9287Calibration::Decoded &board,AR9287IntegratedINI::Report &report,AR9287IntegratedINI::Workspace &workspace) {
        struct Request{const AR9287IntegratedINI::Bus *bus;const AR9287IntegratedINI::Preconditions *pre;
            const AR9287Calibration::Decoded *board;AR9287IntegratedINI::Report *report;AR9287IntegratedINI::Workspace *workspace;
            AR9287IntegratedINI::Result result;};
        Request request{&bus,&pre,&board,&report,&workspace,AR9287IntegratedINI::Result::Blocked};
        if(ops.family!=Family::AR9002||!ops.initialize||context.runtimeOwner)return request.result;
        context.runtimeOwner=&request;
        context.initializeRuntime=[](void *p)->BringupResult{
            auto &r=*static_cast<Request *>(p);
            r.result=AR9287IntegratedINI::run(*r.bus,*r.pre,*r.board,*r.report,*r.workspace);
            if(r.result==AR9287IntegratedINI::Result::PHYCalibrationPending)return BringupResult::AwaitingCalibration;
            return r.report->anyWrite&&!r.report->failureValid&&!r.report->cleanupFailed?
                BringupResult::Prepared:BringupResult::InvalidHardware;
        };
        (void)ops.initialize(context);context.runtimeOwner=nullptr;context.initializeRuntime=nullptr;
        return request.result;
    }
    static AR9287LinuxRegisters::PlannedWrites planAR9287HT20(
        uint32_t diagnostic, uint32_t pcu, uint32_t turbo,
        bool supportedRevision, bool channel1HT20) {
        return AR9287LinuxRegisters::plan(diagnostic, pcu, turbo,
                                           supportedRevision, channel1HT20);
    }

    static constexpr AR9287LinuxParity::Gate rxReadiness(
        const AR9287LinuxParity::Plan &plan) {
        return AR9287LinuxParity::preparationGate(plan);
    }

    static AR9287FullBringup::Result surveyAR9287(
        const AR9287FullBringup::Bus &bus, const SiliconRevision &silicon,
        uint8_t txMask, uint8_t rxMask, uint64_t barLength,
        bool prerequisites, bool busMaster,
        AR9287FullBringup::JournalEntry *journal, size_t capacity,
        AR9287FullBringup::Report &report, bool surveyEnabled,
        bool phyProbeEnabled = false)
    {
        return AR9287FullBringup::run(bus, silicon, txMask, rxMask, barLength,
                                      prerequisites, busMaster, journal,
                                      capacity, report, surveyEnabled,
                                      phyProbeEnabled);
    }

    static bool restoreAR9287(const AR9287FullBringup::Bus &bus,
                              const AR9287FullBringup::JournalEntry *journal,
                              AR9287FullBringup::Report &report)
    {
        return AR9287FullBringup::restore(bus, journal, report); // fail-closed
    }

    // Passive RX is deliberately not started by the INI survey. No caller
    // may infer calibration or DMA readiness from a register readback.
    static constexpr PassiveRXReadiness passiveRXReadiness() {
        return {};
    }
    // Operational evidence comes from the shared PCI/DMA owner, never
    // from an INI survey. The no-argument diagnostic overload stays closed.
    static constexpr PassiveRXReadiness passiveRXReadiness(
        bool calibrated,bool phy,bool descriptors,bool interrupt,bool mappingValidated) {
        return {calibrated,phy,descriptors,interrupt,mappingValidated};
    }
};

} // namespace Ath9k
