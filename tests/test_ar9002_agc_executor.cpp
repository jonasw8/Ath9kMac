#include <cassert>
#include <stdint.h>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9002AGCExecutor.hpp"
namespace A = Ath9k::AR9002AGCExecutor;
struct Mock {
    uint32_t value = 0;
    unsigned polls = 0;
    unsigned writes = 0;
    unsigned delay = 0;
    bool clearAfterTwo = false;
    bool readFails = false;
    bool writeFails = false;
    static bool read(void *ctx, uint32_t addr, uint32_t *v) {
        Mock &s = *static_cast<Mock *>(ctx);
        if (s.readFails || addr != 0x9860) return false;
        ++s.polls;
        if (s.clearAfterTwo && s.polls >= 3) s.value &= ~1U;
        *v = s.value;
        return true;
    }
    static bool write(void *ctx, uint32_t addr, uint32_t v) {
        Mock &s = *static_cast<Mock *>(ctx);
        if (s.writeFails || addr != 0x9860) return false;
        ++s.writes; s.value = v; return true;
    }
    static void sleep(void *ctx, uint32_t us) {
        static_cast<Mock *>(ctx)->delay += us;
    }
};
int main() {
    Mock mock;
    A::Bus bus{&mock, Mock::read, Mock::write, Mock::sleep};
    A::Preconditions pre;
    A::Report report;
    assert(A::run(bus, pre, report) == A::Result::Blocked && mock.writes == 0);
    pre.fullRFAndBoard = pre.synthAndPHYConfigured = pre.txMuted =
        pre.busMasterDisabled = pre.userAuthorized = true;
    mock.clearAfterTwo = true;
    assert(A::run(bus, pre, report) == A::Result::AGCCompleteOnly);
    assert(mock.writes == 2 && mock.delay >= 10 && report.polls >= 2);
    assert((mock.value & 0x10001U) == 0U);
    assert(report.filterBitClearAttempted && !report.requiresHardwareReset);
    Mock poisoned; poisoned.value = 0xdeadbeefU;
    A::Bus bad{&poisoned, Mock::read, Mock::write, Mock::sleep};
    assert(A::run(bad, pre, report) == A::Result::InvalidReadback && poisoned.writes == 0);
    Mock timeout;
    A::Bus timing{&timeout, Mock::read, Mock::write, Mock::sleep};
    assert(A::run(timing, pre, report) == A::Result::TimeoutNeedsReset);
    assert(timeout.delay == 100000 && report.requiresHardwareReset);
    Mock fails; fails.writeFails = true;
    A::Bus failing{&fails, Mock::read, Mock::write, Mock::sleep};
    assert(A::run(failing, pre, report) == A::Result::WriteFailure && report.requiresHardwareReset);
    return 0;
}
