#include "StationAdapterFixture.hpp"
int main(){
 Ath9kPCIDevice d;auto *r=ready(d);assert(r->stationLink&&r->engine.ackEnabled);
 d._boardCalibration.rfSilent=3;mmio[0x4048/4]=1U<<11;
 assert(d.serviceStationTX(nowMs)&&r->rfKillBlocked&&!r->stationLink&&r->active);
 assert(!r->engine.ackEnabled&&(mmio[0x8048/4]&E::kNoACKCTS)==E::kNoACKCTS);
 assert(r->txBlocked&&r->txStopVerified&&!r->txCount);
 assert(d.networkEnable(false)&&d.networkEnable(true));
 assert(!r->engine.ackEnabled&&(mmio[0x8048/4]&E::kNoACKCTS)==E::kNoACKCTS);
 mmio[0x4048/4]=0;assert(d.serviceStationTX(nowMs));
 assert(!r->rfKillBlocked&&!r->txBlocked&&r->engine.ackEnabled&&!r->stationLink);
 assert(r->station.phase==W::Phase::Searching);
 d.stopPassiveRX("rfkill-test-end");d.releasePassiveRX();
 std::puts("RF-kill: automatic ACK/CTS inhibited with QCU idle, down/up cannot bypass block, release restores fresh association policy");
}
