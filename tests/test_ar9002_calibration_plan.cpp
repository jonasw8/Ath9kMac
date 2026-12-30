#include <cassert>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9002CalibrationPlan.hpp"
using namespace Ath9k::AR9002CalibrationPlan;
int main() {
    Requirements no;
    Tracker blocked;
    assert(!blocked.prepare(no));
    assert(blocked.phase() == Phase::AwaitingRFAndBoard);
    Requirements r;
    r.ar9287 = true; r.ht20 = true; r.frequencyMHz = 2412;
    r.rfModeSet = true; r.channelSet = true; r.boardValuesApplied = true;
    r.olcApplied = true;
    assert(readyForCalibration(r));
    Tracker cal;
    assert(cal.prepare(r));
    assert(!cal.agcPoll(kAGCCal, 99999));
    assert(cal.phase() == Phase::AGCPending);
    assert(cal.agcPoll(kAGCFilterCal, 100000));
    assert(cal.beginPAAndNF());
    assert(!cal.paAndNFCompleted(true, false, true));
    assert(cal.paAndNFCompleted(true, true, true));
    assert(!cal.iqCompleted(false));
    assert(cal.iqCompleted(true) && cal.operational());
    Tracker timeout;
    assert(timeout.prepare(r));
    assert(!timeout.agcPoll(kAGCCal, 100000));
    assert(timeout.phase() == Phase::Timeout);
    assert(!timeout.agcPoll(0, 1001));
    assert(timeout.phase() == Phase::InvalidSequence);
    r.transmitMuted = false;
    assert(!readyForCalibration(r));
}
