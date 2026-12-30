#include "../Ath9kMac/Hardware/Families/AR9002/AR9287PHYPlan.hpp"

#include <assert.h>
#include <stdint.h>
#include <vector>

namespace P = Ath9k::AR9287PHYPlan;

static void barrier() {}

int main()
{
    static_assert(P::kModeRowCount == 43, "Linux AR9287_1_1 mode rows");
    static_assert(P::kLinux2GHT20Column == 4, "Linux 2G HT20 selection");
    static_assert(P::kLinux2GHT40Column == 3, "Linux 2G HT40 selection");
    static_assert(P::kModeRows[0].registerOffset == 0x1030, "First mode row");
    static_assert(P::kModeRows[0].ht20Value == 0x160, "HT20 selected, not HT40");
    static_assert(P::kModeRows[0].ht40Value == 0x2c0, "HT40 retained separately");
    static_assert(P::kModeRows[9].registerOffset == 0x9804, "First baseband mode row");
    static_assert(P::kModeRows[9].ht20Value == 0x300, "2G/HT20 PHY mode value");
    static_assert(P::kModeRows[42].registerOffset == 0xa3d8, "Last mode row");
    static_assert(sizeof(P::kNormalCCKFIR) / sizeof(P::kNormalCCKFIR[0]) == 3,
                  "Default 2G CCK FIR coefficients");
    static_assert(P::hasValidChains(3, 3), "Real AR9287 2x2 chain mask");
    static_assert(!P::hasValidChains(0, 3), "No empty TX mask");
    static_assert(!P::hasValidChains(3, 4), "No nonexistent third chain");
    static_assert(P::validateModeRows(), "Every register within 64 KiB BAR");

    const auto silicon = Ath9k::decodeSREV(0x1812ff);
    assert(P::isSupportedRevision(silicon));
    assert(P::modeFingerprint() != 0);

    std::vector<uint32_t> registers(65536 / sizeof(uint32_t), 0);
    Ath9k::ReadOnlyMMIO mmio;
    mmio.attach(registers.data(), 65536, barrier);
    for (size_t i = 0; i < P::kModeRowCount; ++i)
        registers[P::kModeRows[i].registerOffset / 4] =
            P::kModeRows[i].ht20Value;

    P::Report report;
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Inspected);
    assert(report.readCount == P::kProbeCount);
    assert(report.matchingHT20 == P::kProbeCount);
    assert(report.txMask == 3 && report.rxMask == 3);
    assert(report.probeValues[0] == 0x300);

    // Preflight only reads, so a mismatched PHY is still diagnostic success.
    registers[P::kProbeOffsets[0] / 4] = 0;
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Inspected);
    assert(report.matchingHT20 == P::kProbeCount - 1);

    assert(P::inspect(mmio, silicon, false, 3, 3, 65536, report) == P::Result::UnverifiedPLL);
    assert(report.readCount == 0);
    assert(P::inspect(mmio, silicon, true, 0, 3, 65536, report) == P::Result::InvalidChains);
    assert(report.readCount == 0);
    assert(P::inspect(mmio, silicon, true, 3, 3, 8192, report) == P::Result::WindowTooSmall);
    assert(report.readCount == 0);

    const auto wrongSilicon = Ath9k::decodeSREV(0x00000001);
    assert(P::inspect(mmio, wrongSilicon, true, 3, 3, 65536, report) == P::Result::UnsupportedSilicon);
    assert(report.readCount == 0);

    registers[P::kProbeOffsets[0] / 4] = 0xffffffffU;
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Unresponsive);
    mmio.detach();
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Unreadable);
}
