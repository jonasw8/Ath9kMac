#include <cassert>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287AnalogPlan.hpp"
namespace A = Ath9k::AR9287AnalogPlan;
struct Mock {
    uint32_t values[4] = {0,0,0,0};
    unsigned written = 0;
    uint32_t elapsedUs = 0;
    static int index(uint32_t offset) {
        switch(offset) {
        case A::kRF2G3Chain0: return 0;
        case A::kRF2G3Chain1: return 1;
        case A::kTop2: return 2;
        case A::kTXPC0: return 3;
        default: return -1;
        }
    }
    static bool read(void *ctx, uint32_t off, uint32_t *value) {
        int i = index(off);
        if (i < 0) return false;
        *value = static_cast<Mock *>(ctx)->values[i]; return true;
    }
    static bool write(void *ctx, uint32_t off, uint32_t value) {
        int i = index(off);
        if (i < 0) return false;
        auto &m = *static_cast<Mock *>(ctx);
        m.values[i] = value; ++m.written; return true;
    }
    static void delay(void *ctx, uint32_t us) { static_cast<Mock *>(ctx)->elapsedUs += us; }
};
int main() {
    Ath9k::AR9287Calibration::Decoded d;
    A::Plan plan;
    assert(!A::prepare(d, true, plan));
    d.openLoop = true; d.pierCount = 3; d.ctlCount = 12;
    d.db1 = 1; d.db2 = 2; d.obCCK = 3; d.obPSK = 4;
    d.obQAM = 5; d.obPALOff = 6; d.xpaBiasLevel = 2;
    assert(A::prepare(d, true, plan));
    assert(plan.count == 4 && !plan.fullyApplicableToHardware);
    assert(plan.entries[0].offset == 0x7808U);
    assert(plan.entries[1].offset == 0x785cU);
    assert(plan.entries[2].bits == 0x80000000U);
    assert(plan.entries[3].bits == 0x8000U);
    Mock m;
    A::Bus bus{&m, Mock::read, Mock::write, Mock::delay};
    A::Report report;
    assert(!A::runHostModel(plan, bus, false, report) && m.written == 0);
    assert(A::runHostModel(plan, bus, true, report));
    assert(report.written == 4 && !report.uncertain);
    assert(m.written == 4 && m.elapsedUs == 400U);
    assert((m.values[2] & A::kTop2BiasMask) == 0x80000000U);
    assert((m.values[3] & A::kTXPCModeMask) == 0x8000U);
    return 0;
}
