#include "../Ath9kMac/Hardware/Families/AR9002/AR9287INIPlan.hpp"

#include <assert.h>
#include <stdint.h>
#include <vector>

namespace I = Ath9k::AR9287INI;
namespace P = Ath9k::AR9287INIPlan;

static void barrier() {}

int main()
{
    static_assert(I::kCommonRowCount == 365, "Full Linux AR9287 common table");
    static_assert(I::kRXGainRowCount == 258, "Full Linux AR9287 RX table");
    static_assert(I::kTXGainRowCount == 45, "Full Linux AR9287 TX table");
    static_assert(I::kJapanCCKRowCount == 3, "2484-MHz FIR table");
    static_assert(Ath9k::AR9287PHYPlan::kModeRowCount == 43, "Original mode table retained");
    static_assert(P::kProbeCount == 7, "Expected safe read-only register samples");
    static_assert(P::validProbes(), "All sampled registers belong to the intended table");

    static_assert(I::kCommon[0].offset == 0x000c && I::kCommon[0].value == 0,
                  "First Linux common register");
    static_assert(I::kCommon[I::kCommonRowCount - 1].offset == 0x78b8,
                  "Last common register and source ordering");
    static_assert(I::kRXGain[0].offset == 0x9a00 && I::kRXGain[0].value == 0xa120,
                  "2 GHz RX gain column must be selected");
    static_assert(I::kRXGain[I::kRXGainRowCount - 1].offset == 0xa848,
                  "Last Linux RX gain register");
    static_assert(I::kTXGain[0].offset == 0xa300 && I::kTXGain[0].value == 0,
                  "First Linux TX gain register");
    static_assert(I::kTXGain[I::kTXGainRowCount - 1].offset == 0xa274 &&
                  I::kTXGain[I::kTXGainRowCount - 1].value == 0x0a1aa000,
                  "Last Linux TX gain register");
    static_assert(I::kJapan2484CCKFIR[0].offset == 0xa1f4 &&
                  I::kJapan2484CCKFIR[0].value == 0,
                  "Japan-only channel 14 profile must be separate");

    assert(Ath9k::INI::fingerprint(I::kCommon) == 0xd3ba8338U);
    assert(Ath9k::INI::fingerprint(I::kRXGain) == 0xa2733165U);
    assert(Ath9k::INI::fingerprint(I::kTXGain) == 0xe9bbc6b0U);
    assert(Ath9k::INI::fingerprint(I::kJapan2484CCKFIR) == 0xf5d46db0U);

    std::vector<uint32_t> memory(65536 / sizeof(uint32_t), 0);
    Ath9k::ReadOnlyMMIO mmio;
    mmio.attach(memory.data(), 65536, barrier);
    for (size_t i = 0; i < P::kProbeCount; ++i) {
        uint32_t expected = 0xffffffffU;
        assert(P::lookup(P::kProbes[i], expected));
        memory[P::kProbes[i].offset / 4] = expected;
    }

    const auto silicon = Ath9k::decodeSREV(0x1812ff);
    P::Report report;
    const auto snapshot = memory;
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Inspected);
    assert(report.readCount == P::kProbeCount);
    assert(report.matching == P::kProbeCount);
    assert(memory == snapshot); // No register writes under any circumstance.

    memory[P::kProbes[0].offset / 4] = 0;
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Inspected);
    assert(report.readCount == P::kProbeCount);
    assert(report.matching == P::kProbeCount - 1);

    assert(P::inspect(mmio, silicon, false, 3, 3, 65536, report) == P::Result::UnverifiedPLL);
    assert(report.readCount == 0);
    assert(P::inspect(mmio, silicon, true, 0, 3, 65536, report) == P::Result::InvalidChains);
    assert(report.readCount == 0);
    assert(P::inspect(mmio, silicon, true, 3, 3, 8192, report) == P::Result::WindowTooSmall);
    assert(report.readCount == 0);
    const auto wrongSilicon = Ath9k::decodeSREV(0x00000001);
    assert(P::inspect(mmio, wrongSilicon, true, 3, 3, 65536, report) == P::Result::UnsupportedSilicon);
    assert(report.readCount == 0);

    memory[P::kProbes[0].offset / 4] = 0xffffffffU;
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Unresponsive);
    mmio.detach();
    assert(P::inspect(mmio, silicon, true, 3, 3, 65536, report) == P::Result::Unreadable);
}
