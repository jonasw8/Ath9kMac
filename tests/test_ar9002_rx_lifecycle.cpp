#include "../Ath9kMac/Hardware/Common/HardwareLifecycle.hpp"
#include "../Ath9kMac/Hardware/RX/AR9002LegacyRX.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287LinuxParity.hpp"
#include <assert.h>
#include <string.h>
#include <vector>

namespace RX = Ath9k::AR9002LegacyRX;
int main() {
    Ath9k::HardwareLifecycle life;
    assert(!life.beginDiagnostic());
    assert(life.attach());
    assert(life.beginDiagnostic());
    assert(life.canWriteExperimental());
    assert(!life.endDiagnostic(false));
    assert(life.coldResetRequired());
    assert(!life.beginDiagnostic() && !life.stop());

    Ath9k::HardwareLifecycle successful;
    assert(successful.attach() && successful.beginDiagnostic());
    assert(successful.endDiagnostic(true));
    assert(!successful.coldResetRequired() && successful.stop());

    Ath9k::HardwareLifecycle operational;
    assert(operational.attach()&&!operational.receive(true,true,false,true));
    assert(operational.receive(true,true,true,true)&&operational.associated(true));
    assert(operational.phase()==Ath9k::HWPhase::Associated&&operational.stop());
    assert(!operational.resetVerified(false,true)&&operational.resetVerified(true,true));
    assert(operational.phase()==Ath9k::HWPhase::PCIReady);

    static_assert(RX::kRXDP == 0xc, "legacy RXDP");
    static_assert(sizeof(RX::DMADescriptor) == 96, "DMA-only layout");
    RX::DMADescriptor desc[3] = {};
    const uint32_t daddr[3] = {0x1000, 0x1060, 0x10c0};
    const uint32_t baddr[3] = {0x2000, 0x3000, 0x4000};
    assert(RX::setup(nullptr, 3, daddr, baddr, 2048) == RX::RingResult::NullMemory);
    assert(RX::setup(desc, 1, daddr, baddr, 2048) == RX::RingResult::BadCount);
    assert(RX::setup(desc, RX::kMaximumDescriptorCount+1, daddr, baddr, 2048) == RX::RingResult::BadCount);
    assert(RX::setup(desc, 3, daddr, baddr, 4096) == RX::RingResult::BadBufferSize);
    assert(RX::setup(desc, 3, daddr, baddr, 2048) == RX::RingResult::OK);
    assert(desc[0].link == daddr[1] && desc[1].link == daddr[2]);
    assert(desc[2].link == 0 && desc[2].data == baddr[2]);
    assert(desc[0].ctl1 == 2048 && desc[0].ctl0 == 0);
    // Bad DMA API results must never construct a partially aliasing ring.
    const uint32_t repeated[3] = {0x1000, 0x1000, 0x1100};
    assert(RX::setup(desc, 3, repeated, baddr, 2048) == RX::RingResult::AddressCollision);
    const uint32_t overlappingBuffer[3] = {0x2000, 0x2004, 0x4000};
    assert(RX::setup(desc, 3, daddr, overlappingBuffer, 2048) == RX::RingResult::AddressCollision);
    const uint32_t overlapsDesc[3] = {0x1000, 0x1070, 0x1100};
    const uint32_t baddrOverlaps[3] = {0x1000, 0x3000, 0x4000};
    assert(RX::setup(desc, 3, overlapsDesc, baddrOverlaps, 2048) == RX::RingResult::AddressCollision);
    // A DMA address that fits in u32 may still describe a range that
    // crosses the 4-GiB limit of the AR9002 bus-master engine.
    const uint32_t crossingDesc[3] = {0xffffffc0U, 0x1060, 0x10c0};
    assert(RX::setup(desc, 3, crossingDesc, baddr, 2048) == RX::RingResult::BadPhysicalAddress);
    const uint32_t crossingBuffer[3] = {0xfffffff0U, 0x3000, 0x4000};
    assert(RX::setup(desc, 3, daddr, crossingBuffer, 2048) == RX::RingResult::BadPhysicalAddress);
    const uint32_t invalid[3] = {0x1000, 0x1002, 0x1100};
    assert(RX::setup(desc, 3, invalid, baddr, 2048) == RX::RingResult::BadPhysicalAddress);
    std::vector<RX::DMADescriptor> bank(RX::kMaximumDescriptorCount);
    std::vector<uint32_t> descriptors(bank.size()), buffers(bank.size());
    for (size_t i=0;i<bank.size();++i) {
        descriptors[i]=0x20000+static_cast<uint32_t>(128*i);
        buffers[i]=0x40000+static_cast<uint32_t>(2048*i);
    }
    assert(RX::setup(bank.data(),bank.size(),descriptors.data(),buffers.data(),2048)==RX::RingResult::OK);
    assert(bank.front().link==descriptors[1] && bank.back().link==0 && bank.back().data==buffers.back());

    RX::RXGate gate;
    assert(!gate.busMasterOn() && !gate.pcuUnblocked());
    assert(gate.ringMapped() && gate.interruptsMasked());
    assert(gate.busMasterOn() && gate.dmaStarted());
    assert(gate.canUnblockPCU() && gate.pcuUnblocked());
    assert(!gate.canReleaseBuffers());
    assert(gate.beginStop() && !gate.dmaStopped(false));
    assert(!gate.canReleaseBuffers());
    RX::RXGate happy;
    assert(happy.ringMapped() && happy.interruptsMasked());
    assert(happy.busMasterOn() && happy.dmaStarted() && happy.pcuUnblocked());
    assert(happy.beginStop() && happy.dmaStopped(true) && happy.canReleaseBuffers());
    RX::VerifiedFrame frame;
    static uint8_t buffer[64] = {};
    frame.bytes = buffer; frame.length = sizeof(buffer);
    assert(!RX::validFrame(frame));
    frame.descriptorDone = true; frame.fcsOK = true; frame.dmaSynced = true;
    assert(RX::validFrame(frame));
    frame.length = 6000;
    assert(!RX::validFrame(frame));
    static_assert(Ath9k::AR9287LinuxParity::applicableStages() == 15,
                  "do not port AR5008 legacy RF callbacks into AR9287");
    return 0;
}
