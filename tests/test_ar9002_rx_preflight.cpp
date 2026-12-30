#include <cassert>
#include <cstdint>
#include "../Ath9kMac/Hardware/RX/AR9002RXPreflight.hpp"
using namespace Ath9k::AR9002RXPreflight;
struct Fake { uint32_t values[kRegisterCount] = {}; int fail = -1; unsigned reads = 0; };
static bool fakeRead(void *context, uint32_t off, uint32_t *v) {
    Fake &f = *static_cast<Fake *>(context);
    for (size_t i = 0; i < kRegisterCount; ++i) {
        if (kRegisters[i].offset != off) continue;
        if (f.fail == int(i)) return false;
        *v = f.values[i]; ++f.reads; return true;
    }
    return false;
}
int main() {
    Fake poison;
    for (auto &v : poison.values) v = 0xdeadbeefU;
    Report r;
    assert(inspect(fakeRead, &poison, false, r) == Status::InvalidRegisterValues);
    assert(r.reads == 6 && r.invalid == 6 && !reliablePoweredSample(r));
    Fake real;
    real.values[0] = 0; real.values[1] = 0; real.values[2] = 0;
    real.values[3] = 0x2U; real.values[4] = 0x20U; real.values[5] = 0;
    assert(inspect(fakeRead, &real, false, r) == Status::UnpoweredSnapshotOnly);
    assert(r.invalid == 0 && !reliablePoweredSample(r));
    assert(inspect(fakeRead, &real, true, r) == Status::PoweredReadOnlyComplete);
    assert(reliablePoweredSample(r));
    real.values[3] = 0xffffffffU;
    assert(inspect(fakeRead, &real, true, r) == Status::InvalidRegisterValues);
    assert(r.invalid == 1 && !r.valid[3]);
    Fake allZeros;
    assert(inspect(fakeRead, &allZeros, true, r) == Status::UniformValuesUnconfirmed);
    assert(!reliablePoweredSample(r));
    Fake partial; partial.fail = 2;
    assert(inspect(fakeRead, &partial, true, r) == Status::MMIOReadFailed);
    assert(r.reads == 2 && r.failureOffset == kRegisters[2].offset);
    assert(!reliablePoweredSample(r));
    assert(!suspicious(0) && suspicious(0xbaadf00dU));
}
