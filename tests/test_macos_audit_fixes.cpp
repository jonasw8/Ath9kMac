// Acceptance tests for the actual production adapter (A1/A2/A3/A4/A5/A7).
#include "StationAdapterFixture.hpp"
#include <memory>
static int client;
static std::unique_ptr<Ath9kAdvancedRequest> query;
static std::unique_ptr<Ath9kAdvancedReply> reply;
static IOReturn call(Ath9kPCIDevice &d,unsigned op){
    query->version=ATH9K_ADVANCED_ABI;query->size=sizeof(*query);query->operation=op;
    query->token=d._advanced?d._advanced->token:0;
    query->association=d._advanced?d._advanced->association:0;
    query->generation=d._resetGeneration;
    return d.advancedAction(&d,query.get(),reply.get(),&client,nullptr);
}
static void acquire(Ath9kPCIDevice &d){
    assert(d.initializeControl());*query=Ath9kAdvancedRequest();
    query->country[0]='B';query->country[1]='R';assert(!call(d,Ath9kAdvAcquire));
    d._advanced->active=true;d._advanced->association=1;
}
static void dispose(Ath9kPCIDevice &d){
    d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);
    d.releasePassiveRX();d.releaseControl();
}
static size_t elements(uint8_t *p){
    assert(Ath9k::HT20::stationElements(p,128)==37);
    uint8_t wmm[26]={221,24,0,0x50,0xf2,2,1,1,0,0};
    for(unsigned i=0;i<4;++i){wmm[10+4*i]=uint8_t((i<<5)|3U);wmm[11+4*i]=0xa4;}
    memcpy(p+37,wmm,26);p[63]=61;p[64]=22;memset(p+65,0,22);p[65]=1;return 87;
}
static void auth_request(){
    *query=Ath9kAdvancedRequest();query->channel=1;query->flags=Ath9kAdvHT;
    query->powerLimitTwiceDb=40;query->security=Ath9kSecuritySAE;query->ssidLength=3;memcpy(query->ssid,"AP1",3);memcpy(query->bssid,v_ap,6);
    query->dataLength=32;query->data[0]=0xb0;memcpy(query->data+4,v_ap,6);memcpy(query->data+10,v_sta,6);memcpy(query->data+16,v_ap,6);
    W::put16(query->data+24,3);W::put16(query->data+26,1);W::put16(query->data+28,126);W::put16(query->data+30,19);
}
int main(){query.reset(new Ath9kAdvancedRequest);reply.reset(new Ath9kAdvancedReply);
    {
        Ath9kPCIDevice d;auto *r=ready(d,true);acquire(d);
        r->station.config.externalMLME=true;r->security->external=true;
        uint8_t oldKey[16],newKey[16];memset(oldKey,0x31,16);memset(newKey,0x72,16);
        r->security->ccmp.pairwise.install(oldKey);
        uint8_t plain[32]={8,6},wire[64],decoded[64];
        memcpy(plain+4,v_sta,6);memcpy(plain+10,v_ap,6);memcpy(plain+16,v_ap,6);W::put16(plain+22,0x550);
        const uint8_t snap[8]={0xaa,0xaa,3,0,0,0,8,0};memcpy(plain+24,snap,8);
        Ath9k::CCMP::State ap;ap.pairwise.install(oldKey);ap.txPN=9;
        auto n=Ath9k::CCMP::encrypt(ap,plain,sizeof(plain),wire,sizeof(wire));assert(n);
        n=Ath9k::CCMP::decrypt(r->security->ccmp,wire,n,decoded,sizeof(decoded));assert(n==32);
        const uint8_t *assembled=nullptr;
        assert(!r->fragments.accept(decoded,n,true,r->security->ccmp.lastVerifiedPN,nowMs,assembled));
        assert(r->fragments.slots[16].active);
        *query=Ath9kAdvancedRequest();query->algorithm=Ath9kKeyCCMP;query->flags=Ath9kAdvPairwise;
        memcpy(query->bssid,v_ap,6);query->dataLength=16;memcpy(query->data,newKey,16);
        assert(!call(d,Ath9kAdvKey));assert(!r->fragments.slots[16].active);
        ap.pairwise.install(newKey);ap.txPN=10;plain[1]=2;W::put16(plain+22,0x551);memcpy(plain+24,"TESTDATA",8);
        n=Ath9k::CCMP::encrypt(ap,plain,sizeof(plain),wire,sizeof(wire));assert(n);
        n=Ath9k::CCMP::decrypt(r->security->ccmp,wire,n,decoded,sizeof(decoded));assert(n==32);
        n=r->fragments.accept(decoded,n,true,r->security->ccmp.lastVerifiedPN,nowMs+1,assembled);
        assert(!n&&!assembled);
        puts("A1: changed PTK invalidates fragments; independently authenticated old/new fragments cannot be reassembled");
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=ready(d);acquire(d);auto config=r->station.config;config.externalMLME=true;
        assert(r->station.configure(config));auto *a=d._advanced;a->readyPending=true;a->authLength=30;
        a->authFrame[0]=0xb0;memcpy(a->authFrame+4,v_ap,6);memcpy(a->authFrame+10,v_sta,6);memcpy(a->authFrame+16,v_ap,6);
        d.advancedTick(nowMs);assert(r->station.phase==W::Phase::Searching&&a->readyPending&&!r->txCount);
        uint8_t beacon[256]={0x80};memcpy(beacon+10,v_ap,6);memcpy(beacon+16,v_ap,6);beacon[32]=100;beacon[34]=0x21;
        const uint8_t fixed[]={0,3,'A','P','1',1,8,0x82,0x84,0x8b,0x96,0x8c,0x98,0xb0,108,3,1,1};
        memcpy(beacon+36,fixed,sizeof(fixed));const auto n=36+sizeof(fixed)+elements(beacon+36+sizeof(fixed));
        W::State control;assert(control.configure(config));assert(control.beacon(beacon,n,nowMs+1));
        assert(control.rateCount==8&&control.htRequested&&control.htPeer.ready());
        assert(r->station.beacon(beacon,n,nowMs+1));assert(r->station.rateCount==8&&r->station.htRequested);d.advancedTick(nowMs+1);assert(r->station.phase==W::Phase::Authenticating&&!a->readyPending);
        uint8_t association[256]={0x10};memcpy(association+4,v_sta,6);memcpy(association+10,v_ap,6);memcpy(association+16,v_ap,6);association[28]=7;
        r->station.phase=W::Phase::Associating;assert(r->station.managementFrame(association,30+elements(association+30),nowMs+2));
        assert(r->station.htActive&&r->station.rateCount==8);
        puts("A2: Auth Ready waits for target BSS rates and HT capabilities and then associates with HT");
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=ready(d,true);acquire(d);auto *a=d._advanced;
        r->station.config.externalMLME=true;r->security->external=true;a->associatedNotified=true;a->clearEvents();
        r->security->ccmp.pairwise.install(v_ptk+32);r->security->authorized=true;
        d.stationLinkUpdate();assert(r->stationLink);
        d.stopPassiveRX("audit-runtime-stop");d.advancedTick(nowMs+1);
        unsigned disconnected=0;for(unsigned i=0;i<a->count;++i)disconnected+=a->events[(a->head+i)%a->capacity].eventType==Ath9kEventDisconnected;
        assert(!r->active&&r->station.phase==W::Phase::Disabled&&!a->active&&!a->associatedNotified&&disconnected==1);
        puts("A3: runtime stop revokes the external association and emits exactly one Disconnected event");
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=ready(d,true);acquire(d);d._advanced->security=3;
        d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(40),32);
        r->station.config.externalMLME=true;r->station.phase=W::Phase::Backoff;
        d._control->phase=Ath9kConnecting;auth_request();const auto association=d._advanced->association;
        query->flags|=Ath9kAdvContinue;query->dataLength=64;W::put16(query->data+26,2);W::put16(query->data+28,0);
        assert(call(d,Ath9kAdvAuthenticate)==kIOReturnNotReady);assert(d._advanced->association==association&&!d._control->pending);
        auth_request();assert(!call(d,Ath9kAdvAuthenticate));assert(d._control->profile.powerLimitTwiceDb==40);
        puts("A4: retry-only Confirm after Backoff is rejected atomically without creating an association");
        puts("A5: advanced profile carries the requested power ceiling through the regulatory planner");
        dispose(d);
    }
    {
        Ath9kPCIDevice d;ready(d,true);acquire(d);auth_request();
        // Upstream sme.c uses Open System auth with SAE AKM/PMKSA cache.
        query->dataLength=30;W::put16(query->data+24,0);W::put16(query->data+28,0);
        assert(call(d,Ath9kAdvAuthenticate)==kIOReturnNotPermitted);query->flags|=Ath9kAdvPMKSACached;assert(!call(d,Ath9kAdvAuthenticate));
        assert(d._advanced->security==3&&(d._advanced->flags&Ath9kAdvPMF));
        puts("A7: explicit cached-SAE Open System mode preserves SAE AKM and mandatory PMF");
        dispose(d);
    }
}
