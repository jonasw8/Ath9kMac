#include "ControlAdapterFixture.hpp"
static void testMenuScan(){
 // An AP announces itself after the former 350 ms deadline. IQ takes
 // longer than the initial listen window, then the probe gets a reply.
 for(unsigned mode=0;mode<4;++mode){
  Ath9kPCIDevice d;setup(d);auto *c=d._control;auto *r=d._passiveRX;
  const auto metric=[&](const char *key){
   auto *n=static_cast<OSNumber *>(d.getProperty(key));assert(n);return n->unsigned32BitValue();
  };
  const bool passiveOnly=mode==3;
  if(passiveOnly){auto q=request();q.country[0]=q.country[1]='0';assert(!call(d,Ath9kSetCountry,q));}
  auto q=request();q.flags=Ath9kScanActive;
  assert(!call(d,Ath9kScan,q));
  const unsigned ch=passiveOnly?12:6,bit=1U<<(ch-1);
  c->remainingMask=uint16_t(bit);
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  d.controlTick();assert(c->scan&&r->active&&c->channel==ch&&r->scanTX!=passiveOnly);
  const auto start=nowMs;
  nowMs+=470;d.controlTick();assert(c->scan&&!r->txSubmitted);
  if(mode!=1){
   uint8_t p[128],ap[6]={2,0,0,0,9,1};const auto n=advertisement(p,ch,ap);
   // Native WPA2 accepts a TKIP group only with a CCMP pairwise suite.
   p[51]=2;packet(r,r->cursor,p,n);d.drainPassiveRX(1);
   assert(c->cache.count==1&&c->cache.entries[0].security==Ath9kWPA2PSK);
   assert(c->cache.entries[0].flags&Ath9kBSSRSNGroupTKIP);
   assert(c->cache.entries[0].flags&Ath9kBSSRSNPairwiseCCMP);
   p[57]=2;Ath9k::RadioDiscovery::Announcement restricted;
   assert(Ath9k::RadioDiscovery::parse(p,n,ch,-50,nowMs,restricted,true));
   assert(restricted.bss.security==Ath9kUnsupportedSecurity);p[57]=4;
   p[43]=1;packet(r,r->cursor,p,n);d.drainPassiveRX(1); // adjacent DS channel
   packet(r,r->cursor,p,n-1);d.drainPassiveRX(1); // truncated IE
   assert(c->cache.count==1&&c->coverage.rejected==1&&c->coverage.malformed==1);
  }
  nowMs=start+670;d.controlTick();
  if(mode==0||mode==2){
   assert(c->scan&&!r->txSubmitted&&!c->activeScan.sent);
   assert(c->scanProbeDeadline==start+2200);
   if(mode==0){
    nowMs=start+1250;
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;assert(d.configureStationTX());
    d.controlTick();assert(c->activeScan.sent==1&&!c->coverage.probed&&!c->dwellDeadline);
    assert(d.serviceStationTX(nowMs)&&r->txInFlight);
    d.controlTick();assert(c->coverage.probed==bit&&c->dwellDeadline==nowMs+350);
    auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
    ds->status[9]=ds->status[1]=1;mmio[0x0840/4]=0;++nowMs;assert(d.serviceStationTX(nowMs,false));
    uint8_t resp[128];const auto n=advertisement(resp,ch,v_ap);resp[0]=0x50;memcpy(resp+4,v_sta,6);
    nowMs+=285;packet(r,r->cursor,resp,n);d.drainPassiveRX(1);assert(c->cache.count==2);
    nowMs=c->dwellDeadline;
   }else nowMs=start+2200;
   d.controlTick();
  }
  assert(!c->scan&&c->phase==Ath9kIdle&&!c->coverage.running&&!r->retainedForSafety);
  assert(metric("Ath9kForegroundScanSerial")==1&&metric("Ath9kForegroundScanVisitedMask")==bit);
  assert(metric("Ath9kForegroundScanProbeTXMask")==(!mode?bit:0));
  assert(metric("Ath9kForegroundScanProbeTimeoutMask")==((mode==1||mode==2)?bit:0));
  assert(metric("Ath9kForegroundScanHeardMask")==((mode==1)?0:bit));
  assert(metric("Ath9kForegroundScanProbeResponses")==(!mode?1U:0U));
  assert(metric("Ath9kForegroundScanBeacons")==((mode==1)?0U:1U));
  assert(metric("Ath9kForegroundScanFreshBSSCount")==c->cache.count);
  assert(metric("Ath9kForegroundScanResult")==((mode==1||mode==2)?Ath9kScanPassiveFallback:Ath9kScanComplete));
  if(mode)assert(!r->txSubmitted);
  dispose(d);
 }
}
int main(){
 std::unique_ptr<Ath9kControlReply> buffer(new Ath9kControlReply);reply=buffer.get();
 testMenuScan();
 puts("AR9287 menu discovery: delayed IQ/response, mixed RSN listing, no-IR, silent and timeout coverage passed");
 for(bool noIR:{false,true}){
  Ath9kPCIDevice d;setup(d);auto *c=d._control;auto *r=d._passiveRX;
  if(noIR){auto q=request();q.country[0]=q.country[1]='0';assert(call(d,Ath9kSetCountry,q)==0);}
  auto q=request();q.flags=Ath9kScanActive;q.ssidLength=6;memcpy(q.ssid,"hidden",6);
  assert(call(d,Ath9kScan,q)==0);c->remainingMask=uint16_t(1U<<(noIR?11:0));
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active&&c->scan);d.controlTick();assert(!r->txSubmitted);
  if(!noIR){
   const auto calibrationStart=nowMs;
   nowMs+=351;d.controlTick();
   assert(c->scan&&!c->dwellDeadline&&nowMs<c->scanProbeDeadline&&!c->activeScan.sent);
   assert(nowMs>calibrationStart+350);
  }
  d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
  r->iqStarted=true;r->nextIQMs=nowMs+1200000;
  if(noIR){assert(!r->scanTX&&!r->stationRequested);d.controlTick();assert(!r->txSubmitted);dispose(d);continue;}
  assert(r->scanTX&&r->stationRequested&&r->station.phase==W::Phase::Disabled);
  assert(d.configureStationTX());r->rfKillBlocked=true;d.controlTick();assert(!c->activeScan.sent);
  r->rfKillBlocked=false;d.controlTick();assert(c->activeScan.sent==1&&r->txCount==1);
  assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->stationLink);
  d.controlTick();assert(c->activeScan.submitted&&c->dwellDeadline==nowMs+350);
  assert(deviceTXBytes()[2048]==0x40&&!memcmp(deviceTXBytes()+2048+26,"hidden",6));
  auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes());assert(ds->control[1]&0x01000000U);
  ds->status[9]=ds->status[1]=1;mmio[0x0840/4]=0;++nowMs;assert(d.serviceStationTX(nowMs,false));
  uint8_t response[128];const auto n=advertisement(response,1,v_ap);response[0]=0x50;memcpy(response+4,v_sta,6);
  packet(r,r->cursor,response,n);d.drainPassiveRX(1);
  assert(c->cache.count==1&&c->cache.entries[0].ssidLength==3&&!r->stationLink);
  assert(call(d,Ath9kCancelScan)==0);for(unsigned i=0;i<400&&c->scan;++i)step(d);
  assert(!c->scan&&!r->active&&!r->retainedForSafety);dispose(d);
 }
 puts("Active scan runtime: IQ/RF-kill/NO-IR gates, actual Probe TX descriptor, response cache and cancel with retained DMA ownership passed");
}
