#include "../Ath9kMac/Hardware/Families/AR9002/AR9287ChannelPlan.hpp"

#include <assert.h>
#include <vector>

namespace P = Ath9k::AR9287ChannelPlan;

static void barrier() {}

int main()
{
    static_assert(P::selection(2412) == (2412U * 65536U) / 15U,
                  "AR9002 fractional 2G channel selection");
    static_assert(P::synthLow30(2412) ==
                  (0x30000000U | (2412U * 65536U) / 15U),
                  "AR9002 2G bMode and fracMode");

    const auto silicon = Ath9k::decodeSREV(1577727);
    P::Report report;
    assert(P::prepare(silicon, 3, 3, 1, 65536, true, report) ==
           P::Result::PreparedReadOnly);
    assert(report.channel == 1 && report.widthMHz == 20 &&
           report.frequencyMHz == 2412 && !report.japanCCK &&
           !report.writesAllowed && !report.transmitAllowed);
    assert(report.synthSelection == P::selection(2412));

    std::vector<uint32_t> registers(65536 / sizeof(uint32_t));
    registers[P::kSynthControl / 4] = 0xc5000000U;
    registers[P::kRXChainmask / 4] = 0x00000003U;
    registers[P::kPHYActive / 4] = 0x00000000U;
    Ath9k::ReadOnlyMMIO mmio;
    mmio.attach(registers.data(), registers.size() * 4, barrier);
    assert(P::inspect(mmio, report) == P::Result::PreparedReadOnly);
    assert(report.readCount == 3 && report.synthInitial == 0xc5000000U &&
           report.synthPreservingUpperBits ==
               (0xc0000000U | P::synthLow30(2412)) &&
           report.rxChainmaskInitial == 3 && report.phyActiveInitial == 0);
    assert(registers[P::kSynthControl / 4] == 0xc5000000U);
    assert(!report.writesAllowed && !report.transmitAllowed);

    assert(P::prepare(silicon, 3, 3, 13, 65536, true, report) ==
           P::Result::PreparedReadOnly);
    assert(report.frequencyMHz == 2472);
    assert(P::prepare(silicon, 3, 3, 14, 65536, true, report) ==
           P::Result::UnsupportedChannel); // 2484 MHz is 11b only, not HT20
    assert(P::prepare(silicon, 3, 3, 0, 65536, true, report) ==
           P::Result::UnsupportedChannel);
    assert(P::prepare(silicon, 0, 3, 1, 65536, true, report) ==
           P::Result::InvalidChains);
    assert(P::prepare(silicon, 3, 3, 1, 1024, true, report) ==
           P::Result::InvalidBAR);
    assert(P::prepare(silicon, 3, 3, 1, 65536, false, report) ==
           P::Result::PrerequisitesMissing);
    assert(P::prepare(Ath9k::decodeSREV(0), 3, 3, 1, 65536,
                      true, report) == P::Result::UnsupportedSilicon);

    assert(P::prepare(silicon, 3, 3, 1, 65536, true, report) ==
           P::Result::PreparedReadOnly);
    registers[P::kSynthControl / 4] = 0xffffffffU;
    assert(P::inspect(mmio, report) == P::Result::Unreadable);
    assert(report.readCount == 0);
    mmio.detach();
}
