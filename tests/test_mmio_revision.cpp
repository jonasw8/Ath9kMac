#include "../Ath9kMac/Hardware/Common/ReadOnlyMMIO.hpp"
#include "../Ath9kMac/Hardware/Common/SiliconRevision.hpp"

#include <assert.h>
#include <stdint.h>

static void testBarrier() {}

int main()
{
    using Ath9k::ReadOnlyMMIO;
    static_assert(ReadOnlyMMIO::valid32(4, 0), "single register window");
    static_assert(!ReadOnlyMMIO::valid32(3, 0), "short window");
    static_assert(!ReadOnlyMMIO::valid32(8, 1), "misaligned register");
    static_assert(!ReadOnlyMMIO::valid32(8, 8), "out of bounds");
    static_assert(!ReadOnlyMMIO::valid32(UINT64_MAX, UINT32_MAX), "misaligned largest offset");

    uint32_t words[2] = {0x12345678U, 0x180003ffU};
    ReadOnlyMMIO mmio;
    uint32_t value = 0;
    assert(!mmio.read32(0, value));
    mmio.attach(words, sizeof(words), testBarrier);
    assert(mmio.read32(0, value) && value == 0x12345678U);
    assert(mmio.read32(4, value) && value == words[1]);
    assert(!mmio.read32(2, value));
    assert(!mmio.read32(8, value));
    mmio.detach();
    assert(!mmio.read32(0, value));

    constexpr uint32_t sample = (0x180U << 12) | (3U << 8) | 0xffU;
    constexpr auto rev = Ath9k::decodeSREV(sample);
    static_assert(rev.valid && rev.extended, "extended SREV");
    static_assert(rev.macVersion == Ath9k::kAR9287MACVersion, "AR9287 version");
    static_assert(rev.macRevision == 3, "AR9287 silicon revision");
    static_assert(Ath9k::isAR9287(rev), "AR9287 matching");
    static_assert(!Ath9k::decodeSREV(0).valid, "zero is not a valid ID");
    static_assert(!Ath9k::decodeSREV(0xffffffffU).valid, "unresponsive PCI BAR");
    static_assert(Ath9k::decodeSREV(0xc1U).macRevision == 1, "legacy format");
    static_assert(!Ath9k::isAR9287(Ath9k::decodeSREV((0x1c0U << 12) | 0xffU)),
                  "reject unexpected model");
    return 0;
}
