#include "StationAdapterFixture.hpp"
#include <memory>
static std::unique_ptr<Ath9kAdvancedRequest> q;
static std::unique_ptr<Ath9kAdvancedReply> reply;
static int client=0,other=0;
static IOReturn call(Ath9kPCIDevice &d,unsigned operation){q->version=ATH9K_ADVANCED_ABI;q->size=sizeof(*q);q->operation=operation;
 q->token=d._advanced?d._advanced->token:0;q->association=d._advanced?d._advanced->association:0;q->generation=d._resetGeneration;
 return d.advancedAction(&d,q.get(),reply.get(),&client,nullptr);}
static void request(){*q=Ath9kAdvancedRequest();*reply=Ath9kAdvancedReply();}
static void close(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();}
int main(){q.reset(new Ath9kAdvancedRequest);reply.reset(new Ath9kAdvancedReply);
 {Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());request();q->country[0]='B';q->country[1]='R';assert(call(d,Ath9kAdvAcquire)==0);
  assert(reply->token&&reply->rxChannelMask);const auto token=reply->token;
  assert(d.advancedAction(&d,q.get(),reply.get(),&other,nullptr)==kIOReturnBusy);
  auto *a=d._advanced;a->active=true;a->association=1;r->station.config.externalMLME=true;r->security->external=true;
  request();q->algorithm=Ath9kKeyCCMP;q->flags=Ath9kAdvPairwise;memcpy(q->bssid,v_ap,6);q->dataLength=16;memset(q->data,7,16);
  assert(call(d,Ath9kAdvKey)==0);r->security->ccmp.txPN=42;r->security->ccmp.pairwise.replay[0]=75;
  assert(call(d,Ath9kAdvKey)==0&&r->security->ccmp.txPN==42&&r->security->ccmp.pairwise.replay[0]==75);
  request();q->flags=1;assert(call(d,Ath9kAdvPort)==0&&!r->security->authorized);
  a->m4Acknowledged=true;a->flags|=Ath9kAdvPMF;assert(call(d,Ath9kAdvPort)==0&&!r->security->authorized);
  request();q->algorithm=Ath9kKeyBIPCMAC128;q->keyIndex=4;q->dataLength=16;memset(q->data,8,16);assert(call(d,Ath9kAdvKey)==0);
  request();q->flags=1;assert(call(d,Ath9kAdvPort)==0&&r->security->authorized);
  request();q->version=ATH9K_ADVANCED_ABI;q->size=sizeof(*q);q->operation=Ath9kAdvKey;q->token=token+1;assert(d.advancedAction(&d,q.get(),reply.get(),&client,nullptr)==kIOReturnNotPrivileged);
  // Critical event loss closes the port and wipes CPU key state immediately.
  for(unsigned i=0;i<=a->capacity;++i)d.advancedEvent(Ath9kEventManagement,nullptr,0);
  assert(a->fatal&&!r->security->authorized&&!r->security->ccmp.pairwise.installed);
  d.advancedTick(nowMs);assert(d._control->phase==Ath9kRadioError);close(d);
 }
 {Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());request();q->country[0]='B';q->country[1]='R';assert(call(d,Ath9kAdvAcquire)==0);
  d._control->owned=true;d._control->phase=Ath9kConnected;d._control->channel=1;d._control->profileValid=true;
  auto &p=d._control->profile;p.version=1;p.size=sizeof(p);p.channel=1;p.powerLimitTwiceDb=20;p.security=1;p.flags=Ath9kHT20;
  p.ssidLength=3;memcpy(p.ssid,"AP1",3);memcpy(p.bssid,v_ap,6);memcpy(p.country,"BR",2);
  r->security->authorized=true;r->security->ccmp.pairwise.install(v_ptk+32,0);r->security->ccmp.txPN=123;
  r->security->ccmp.pairwise.replay[0]=321;r->stationLink=true;
  d._iqIntegratedReport.asyncIQ.report.iqLastCompleteMs=nowMs;r->txCount=0;
  mmio[C::kTiming4/4]|=C::kIQEnable;
  mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
  d._iqIntegratedReport.spurSelected=true; // Exercise the full reset fallback.
  assert(d.startBackgroundScan());auto *b=d._advanced->background;b->remaining=2;
  // No off-channel operation before the PM=1 null has been acknowledged.
  auto gen=d._resetGeneration;assert(d.serviceBackgroundScan(nowMs));assert(d._resetGeneration==gen&&b->waiting);
  r->txCount=0;d.backgroundTXComplete(true,false);assert(d.serviceBackgroundScan(nowMs)&&d._resetGeneration==gen);
  r->txCount=0;d.backgroundTXComplete(true,true);emulateAGC=emulateNF=true;
  assert(d.serviceBackgroundScan(nowMs)&&b->detached&&b->security->ccmp.txPN==123&&r->security==nullptr);
  for(unsigned i=0;i<1500&&d._advanced->background;++i){nowMs+=10;
   if(d._resetReinitPending||d._integratedAsyncPending||r->active)d.continueIntegratedIQ();
   d.serviceBackgroundScan(nowMs);
   if(d._advanced->background&&b->phase==Ath9kBackgroundState::Exit&&b->waiting){r->txCount=0;d.backgroundTXComplete(false,true);}
  }
  if(d._advanced->background||!r->active||r->station.phase!=W::Phase::Associated)fprintf(stderr,"BG failure bg=%p phase=%d active=%d station=%u error=%s retained=%d now=%llu\n",(void*)d._advanced->background,d._advanced->background?int(b->phase):-1,r->active,unsigned(r->station.phase),d._control->error,r->retainedForSafety,(unsigned long long)nowMs);
  assert(!d._advanced->background&&r->active&&r->station.phase==W::Phase::Associated);
  assert(r->security&&r->security->ccmp.txPN==123&&r->security->ccmp.pairwise.replay[0]==321);
  assert(r->stationLink&&d._control->scanSerial==1&&d._resetGeneration>=gen+2);
  close(d);
 }
 {Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());d._control->owned=true;d._devicePMRegistered=true;
  d._control->profileValid=true;d._control->phase=Ath9kConnected;r->security->authorized=true;r->stationLink=true;
  d._iqIntegratedReport.asyncIQ.report.iqLastCompleteMs=nowMs;mmio[C::kTiming4/4]|=C::kIQEnable;
  auto control=std::make_unique<Ath9kControlReply>();Ath9kControlRequest scan={};scan.version=1;scan.size=sizeof(scan);scan.flags=Ath9kScanBackground;
  assert(d.controlRequest(Ath9kScan,scan,*control)==0&&control->scanning&&control->linkUp&&d._advanced->background);
  // Cancellation still sends PM=0 when the enter null was ACKed; Forget
  // revokes CPU keys even while they are detached from the live resources.
  assert(d.controlRequest(Ath9kCancelScan,scan,*control)==0&&d._advanced->background->cancel);
  const uint8_t eapol[]={2,3,0,0};
  assert(!d.advancedEAPOL(eapol,sizeof(eapol))); // Native supplicant still receives it.
  assert(d._advanced->background->phase==Ath9kBackgroundState::Exit);
  d.abortBackgroundScan();close(d);
 }
 {Ath9kPCIDevice d;ready(d);assert(d.initializeControl());IOUserClient *client=nullptr;
  testTask=reinterpret_cast<task_t>(1);testConsole=testForeground=true;testRoot=false;
  assert(d.newUserClient(testTask,nullptr,1,nullptr,&client)==kIOReturnUnsupported);
  assert(d.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==0&&client);
  request();q->version=ATH9K_ADVANCED_ABI;q->size=sizeof(*q);q->operation=Ath9kAdvAcquire;
  IOExternalMethodArguments args={};args.structureInput=q.get();args.structureInputSize=sizeof(*q);args.structureOutput=reply.get();args.structureOutputSize=sizeof(*reply);
  assert(client->externalMethod(7,&args)==0&&reply->token);
  --args.structureOutputSize;assert(client->externalMethod(7,&args)==kIOReturnBadArgument);++args.structureOutputSize;
  args.scalarInputCount=1;assert(client->externalMethod(7,&args)==kIOReturnBadArgument);args.scalarInputCount=0;
  testForeground=false;assert(client->externalMethod(7,&args)==kIOReturnNotPrivileged);testForeground=true;
  for(const auto version:{3U,ATH9K_ADVANCED_ABI+1U}){
   q->version=version;memset(reply.get(),0xa5,sizeof(*reply));assert(client->externalMethod(7,&args)==kIOReturnBadArgument);
   for(size_t i=0;i<sizeof(*reply);++i)assert(!reinterpret_cast<const uint8_t *>(reply.get())[i]);
  }
  client->free();close(d);
 }
 {Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());d._control->owned=true;d._control->channel=1;
  r->security->authorized=true;r->stationLink=true;d._iqIntegratedReport.asyncIQ.report.iqLastCompleteMs=nowMs;mmio[C::kTiming4/4]|=C::kIQEnable;
  request();q->country[0]='B';q->country[1]='R';assert(call(d,Ath9kAdvAcquire)==0);auto *a=d._advanced;a->active=true;a->association=1;
  r->security->external=r->station.config.externalMLME=true;assert(d.startBackgroundScan());
  const uint8_t eapol[]={2,3,0,0};assert(d.advancedEAPOL(eapol,sizeof(eapol)));assert(a->background->phase==Ath9kBackgroundState::Exit);
  request();q->algorithm=Ath9kKeyCCMP;q->flags=Ath9kAdvPairwise;q->dataLength=16;memcpy(q->bssid,v_ap,6);memset(q->data,9,16);
  assert(call(d,Ath9kAdvKey)==0&&r->security->ccmp.pairwise.installed);
  assert(a->background->cancel&&!a->background->detached&&!a->background->remaining);
  d.abortBackgroundScan();close(d);
 }
 puts("Advanced SME: owner/token fencing, key reinstall PN, M4/IGTK controlled port, overflow revocation and background reset/return preserving security passed");
}
