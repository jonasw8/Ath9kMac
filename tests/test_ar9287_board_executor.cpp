#include <cassert>
#include <stdint.h>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287BoardExecutor.hpp"
namespace B = Ath9k::AR9287BoardExecutor;
namespace BV = Ath9k::AR9287BoardValues;
struct Mock {
    uint32_t regs[3] = {0x00a5a5a5, 0x00880808, 0};
    unsigned writes = 0;
    bool poisoned = false;
    bool failSecond = false;
    static unsigned index(uint32_t addr) { return (addr - 0x9800U) / 4U; }
    static bool read(void *ctx, uint32_t addr, uint32_t *v) {
        Mock &s = *static_cast<Mock *>(ctx);
        if (addr != 0x9800 && addr != 0x9804) return false;
        *v = s.poisoned ? 0xdeadbeef : s.regs[index(addr)]; return true;
    }
    static bool write(void *ctx, uint32_t addr, uint32_t v) {
        Mock &s = *static_cast<Mock *>(ctx);
        if (s.failSecond && s.writes == 1) return false;
        s.regs[index(addr)] = v; ++s.writes; return true;
    }
};
int main() {
    BV::Plan plan;
    plan.count = 2;
    plan.entries[0] = {0x9800U, 0x000000ffU, 0x43U, BV::Kind::Masked};
    plan.entries[1] = {0x9804U, 0xffffffffU, 0x12345678U, BV::Kind::Direct};
    Mock m;
    B::Bus bus{&m, Mock::read, Mock::write};
    B::Preconditions pre;
    B::Report rep;
    assert(B::runDigital(plan, bus, pre, rep) == B::Result::Blocked);
    assert(m.writes == 0);
    pre.eepromValid = pre.iniAndChannelSet = pre.analogProcedureReady =
        pre.txMuted = pre.busMasterDisabled = pre.explicitlyAuthorized = true;
    assert(B::runDigital(plan, bus, pre, rep) == B::Result::DigitalOnlyWritten);
    assert(rep.digitalWrites == 2 && !rep.stateUncertain);
    assert(m.regs[0] == 0x00a5a543U && m.regs[1] == 0x12345678U);
    Mock poison; poison.poisoned = true;
    B::Bus b2{&poison, Mock::read, Mock::write};
    assert(B::runDigital(plan, b2, pre, rep) == B::Result::InvalidReadback);
    assert(poison.writes == 0);
    Mock fail; fail.failSecond = true;
    B::Bus b3{&fail, Mock::read, Mock::write};
    assert(B::runDigital(plan, b3, pre, rep) == B::Result::WriteFailure);
    assert(rep.stateUncertain && rep.digitalWrites == 1 && rep.failedIndex == 1);
    return 0;
}
