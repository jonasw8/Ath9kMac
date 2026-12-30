#include "StationAdapterFixture.hpp"
static int owner;
static Ath9kAdvancedRequest q;
static Ath9kAdvancedReply reply;
static IOReturn call(Ath9kPCIDevice &d,unsigned op){q.version=ATH9K_ADVANCED_ABI;q.size=sizeof(q);q.operation=op;
 q.token=d._advanced?d._advanced->token:0;q.association=d._advanced?d._advanced->association:0;q.generation=d._resetGeneration;
 return d.advancedAction(&d,&q,&reply,&owner,nullptr);}
static void dispose(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();}
static void eapol(Ath9kPCIDevice &d,bool final,uint64_t cookie){
 q=Ath9kAdvancedRequest();q.cookie=cookie;q.dataLength=final?99:102;
 q.data[0]=2;q.data[1]=3;q.data[3]=uint8_t(q.dataLength-4);q.data[4]=2;
 q.data[5]=final?3:1;q.data[6]=8;q.data[98]=final?0:3;
 assert(!call(d,Ath9kAdvEAPOL));
}
static void ack(Ath9kPCIDevice &d){
 auto *descriptor=reinterpret_cast<T::Descriptor *>(txTestBytes);
 descriptor->status[9]=1;descriptor->status[1]=1;mmio[0x0840/4]=0;nowMs+=20;
 assert(d.serviceStationTX(nowMs,false));
}
static void voluntaryDisconnect(bool protect,bool receiveACK){
 Ath9kPCIDevice d;auto *r=ready(d,protect);assert(d.initializeControl());
 q=Ath9kAdvancedRequest();assert(!call(d,Ath9kAdvAcquire));
 auto *a=d._advanced;a->active=true;a->association=1;
 r->station.config.externalMLME=true;
 Ath9k::CCMP::State accessPoint;
 if(protect){
  r->security->external=r->security->authorized=r->security->pmf.negotiated=true;
  r->security->ccmp.pairwise.install(v_ptk+32);
  accessPoint.pairwise.install(v_ptk+32);
  d.stationLinkUpdate();
 }
 q=Ath9kAdvancedRequest();q.dataLength=2;W::put16(q.data,8);memcpy(q.bssid,v_ap,6);
 assert(r->stationLink&&!call(d,Ath9kAdvDisconnect)&&d._control->disconnectTXPending&&r->txCount==1);
 assert(!r->security||!r->security->ccmp.pairwise.installed);
 q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyNone;assert(!call(d,Ath9kAdvKey));
 d.releaseAdvancedClient(&owner);assert(!a->owner&&d._control->disconnectTXPending);
 d.controlTick();assert(r->txInFlight&&r->txSlots[0].disconnect);
 const auto *wire=txTestBytes+2048;uint8_t clear[64];
 if(protect){
  assert(wire[1]&0x40U);
  assert(Ath9k::PMF::decrypt(accessPoint,wire,r->txSlots[0].length,clear,sizeof(clear))==26);
  wire=clear;
 }
 assert(wire[0]==0xc0&&W::equal(wire+4,v_ap,6)&&W::le16(wire+24)==8);
 if(receiveACK)ack(d);else nowMs=d._control->disconnectDeadline;
 d.controlTick();
 assert(!r->active&&!r->security&&!r->stationLink&&d._control->phase==Ath9kIdle);
 assert(static_cast<OSString *>(properties["Ath9kDisconnectTXStatus"])->isEqualTo(receiveACK?"acked":"deadline"));
 dispose(d);
}
static void reassociation(){
 Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());
 q=Ath9kAdvancedRequest();assert(!call(d,Ath9kAdvAcquire));
 auto *a=d._advanced;a->active=true;a->association=1;
 r->station.config.externalMLME=true;r->station.phase=W::Phase::Associating;
 a->associationIELength=34;a->associationIEs[0]=0x20;
 uint8_t response[30]={0x10};memcpy(response+4,v_sta,6);memcpy(response+10,v_ap,6);memcpy(response+16,v_ap,6);
 W::put16(response+28,1);
 assert(d.advancedManagement(response,sizeof(response))&&!a->count&&!a->associatedNotified);
 response[0]=0x30;
 assert(d.advancedManagement(response,sizeof(response))&&a->associatedNotified&&a->count==1);
 const auto &event=a->events[a->head];
 assert(event.eventType==Ath9kEventAssociated&&event.dataLength==sizeof(response)&&!memcmp(event.data,response,sizeof(response)));
 assert(d.advancedManagement(response,sizeof(response))&&a->count==1);
 dispose(d);
}
static void associationComeback(bool validInterval){
 Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());
 q=Ath9kAdvancedRequest();assert(!call(d,Ath9kAdvAcquire));
 auto *a=d._advanced;a->active=true;a->association=1;a->security=Ath9kSecuritySAE;
 auto *c=d._control;c->owned=c->profileValid=true;c->phase=Ath9kConnecting;c->readyDeadline=nowMs+180000;
 r->station.config.externalMLME=r->security->external=true;
 r->station.phase=W::Phase::Authenticating;r->station.aid=0;
 q=Ath9kAdvancedRequest();q.flags=Ath9kAdvPMF;q.cookie=42;q.dataLength=28;
 memcpy(q.data+4,v_ap,6);memcpy(q.data+10,v_sta,6);memcpy(q.data+16,v_ap,6);
 assert(!call(d,Ath9kAdvAssociate)&&r->txCount==1);
 assert(d.serviceStationTX(nowMs)&&r->txInFlight);ack(d);
 q.flags|=Ath9kAdvContinue;
 assert(!call(d,Ath9kAdvAssociate)&&r->txCount==1);
 a->clearEvents();
 uint8_t response[37]={0x10};memcpy(response+4,v_sta,6);memcpy(response+10,v_ap,6);memcpy(response+16,v_ap,6);
 W::put16(response+26,30);
 response[30]=56;response[31]=5;response[32]=3;W::put16(response+33,25000);
 const auto rejectionLength=validInterval?sizeof(response):sizeof(response)-1;
 assert(d.advancedManagement(response,rejectionLength)&&a->count==1);
 const auto &event=a->events[a->head];
 assert(event.eventType==Ath9kEventManagement&&event.dataLength==rejectionLength&&
        !memcmp(event.data,response,rejectionLength));
 if(!validInterval){
  assert(r->station.phase==W::Phase::Backoff&&r->station.status==30);
  dispose(d);return;
 }
 assert(r->station.phase==W::Phase::Associating&&r->station.status==30&&!r->txCount);
 assert(call(d,Ath9kAdvAssociate)==kIOReturnNotReady);
 q.flags&=~Ath9kAdvContinue;++q.cookie;
 assert(call(d,Ath9kAdvAssociate)==kIOReturnNotReady);
 const auto retryAt=nowMs+25600;
 nowMs+=1500;
 r->station.tick(nowMs);d.controlTick();
 assert(r->station.phase==W::Phase::Associating&&r->active&&d._iqIntegratedReport.iqValid);
 W::put16(response+26,0);W::put16(response+28,3);
 assert(d.advancedManagement(response,30)&&a->count==1&&!a->associatedNotified);
 nowMs=retryAt;
 --q.cookie;assert(call(d,Ath9kAdvAssociate)==kIOReturnNotReady);
 ++q.cookie;assert(!call(d,Ath9kAdvAssociate)&&r->txCount==1&&a->association==1);
 assert(d.advancedManagement(response,30)&&a->associatedNotified&&a->count==2);
 assert(a->events[(a->head+1)%a->capacity].eventType==Ath9kEventAssociated);
 assert(r->station.phase==W::Phase::Associated&&r->station.aid==3&&!r->security->authorized&&!r->stationLink);
 dispose(d);
}
static void handshake(bool hardware,bool inFlight){
 Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());
 q=Ath9kAdvancedRequest();assert(!call(d,Ath9kAdvAcquire));
 auto *a=d._advanced;a->active=true;a->association=1;a->associatedNotified=true;
 r->station.config.externalMLME=r->security->external=true;
 r->station.config.hardwareRXCCMP=hardware;
 eapol(d,false,0);assert(d.serviceStationTX(nowMs)&&r->txInFlight);ack(d);
 assert(!a->m4Acknowledged&&!r->security->authorized);
 eapol(d,true,42);
 if(inFlight)assert(d.serviceStationTX(nowMs)&&r->txInFlight);
 q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyCCMP;q.flags=Ath9kAdvPairwise;q.dataLength=16;q.cookie=42;
 memcpy(q.bssid,v_ap,6);memset(q.data,0x51,16);assert(!call(d,Ath9kAdvKey));
 assert(r->txCount==1&&r->txExternalM4[r->txHead]==42&&!r->txInFlight);
 q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyCCMP;q.keyIndex=1;q.dataLength=16;
 memset(q.data,0x23,16);assert(!call(d,Ath9kAdvKey)&&r->txCount==1);
 q=Ath9kAdvancedRequest();q.flags=1;assert(!call(d,Ath9kAdvPort)&&!r->security->authorized);
 assert(d.serviceStationTX(nowMs)&&r->txInFlight);ack(d);
 assert(a->m4Acknowledged&&r->security->authorized&&r->stationLink);
 dispose(d);
}
int main(){
 voluntaryDisconnect(false,true);
 voluntaryDisconnect(true,true);
 voluntaryDisconnect(true,false);
 reassociation();
 associationComeback(true);
 associationComeback(false);
 for(bool offload:{false,true})for(bool published:{false,true})handshake(offload,published);

 Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());q=Ath9kAdvancedRequest();assert(!call(d,Ath9kAdvAcquire));
 auto *a=d._advanced;a->active=true;a->association=1;r->station.config.externalMLME=r->security->external=true;
 a->flags=Ath9kAdvFT|Ath9kAdvPMF;
 q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyCCMP;q.flags=Ath9kAdvPairwise;q.dataLength=16;memcpy(q.bssid,v_ap,6);memset(q.data,0x51,16);
 assert(!call(d,Ath9kAdvKey));q=Ath9kAdvancedRequest();q.flags=1|Ath9kAdvFT;
 assert(call(d,Ath9kAdvPort)==kIOReturnNotPermitted&&!r->security->authorized);
 a->associatedNotified=true;assert(call(d,Ath9kAdvPort)==kIOReturnNotReady&&!r->security->authorized); // Missing IGTK.
 q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyBIPCMAC128;q.keyIndex=4;q.dataLength=16;memset(q.data,0x71,16);assert(!call(d,Ath9kAdvKey));
 q=Ath9kAdvancedRequest();q.flags=1|Ath9kAdvFT;assert(!call(d,Ath9kAdvPort)&&r->security->authorized); // FT confirmation was one-shot.
 q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyCCMP;q.flags=Ath9kAdvPairwise;q.dataLength=16;memcpy(q.bssid,v_ap,6);memset(q.data,0x52,16);
 assert(!call(d,Ath9kAdvKey));q=Ath9kAdvancedRequest();q.flags=1;assert(!call(d,Ath9kAdvPort)&&!r->security->authorized);
 q.flags|=Ath9kAdvFT;assert(call(d,Ath9kAdvPort)==kIOReturnNotPermitted); // Rekey cannot reuse FT authorization.
 a->m4Acknowledged=true;q.flags=1;assert(!call(d,Ath9kAdvPort)&&r->security->authorized);
 // An actual protected PMF deauthentication is copied to the event queue
 // before the crypto receive workspace is wiped; only one event is emitted.
 r->security->pmf.negotiated=true;
 uint8_t deauth[26]={0xc0};memcpy(deauth+4,v_sta,6);memcpy(deauth+10,v_ap,6);memcpy(deauth+16,v_ap,6);W::put16(deauth+24,3);
 Ath9k::CCMP::State ap;ap.pairwise.install(r->security->ccmp.pairwise.bytes);uint8_t wire[64];const auto n=Ath9k::PMF::encrypt(ap,deauth,sizeof(deauth),wire,sizeof(wire));assert(n);
 a->clearEvents();assert(d.advancedManagement(wire,n));d.advancedTick(nowMs);assert(!a->active&&a->count==1);
 const auto &event=a->events[a->head];assert(event.eventType==Ath9kEventDisconnected&&event.dataLength==26&&W::le16(event.data+24)==3);
 assert(!r->security->ccmp.pairwise.installed&&!r->security->authorized);dispose(d);
 puts("External security: association comeback, FT/PTK/IGTK gates, rekey M4 fence and PMF deauthentication passed");
}
