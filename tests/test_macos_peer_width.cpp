// Estado HT40 já negociado, no simulador da própria kext.
#include "HTAdapterFixture.hpp"
int main(){
    for (bool indirect : {false,true}) {
        Ath9kPCIDevice d;
        auto *r=ready(d,true,indirect);
        authorize(d);
        r->blockAck.tx.active=true;r->blockAck.tx.window=16;
        auto &s=r->station;
        s.config.secondary=s.htPeer.secondary=1;
        s.ht40Active=s.htPeer.wide=s.htPeer.operationWide=s.htPeer.shortGI40=true;
        r->htRuntimeConfigured=false;
        assert(d.serviceStationTX(nowMs)&&!r->txInFlight&&r->htRuntimeConfigured);
        uint8_t action[64];
        management(r,action);
        action[24]=7;action[25]=0;action[26]=0;
        const bool handled=d.receiveHTManagement(action,27);
        uint8_t ether[512]={};
        memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
        assert(d.networkOutput(ether,sizeof(ether))&&r->txInFlight);
        assert(!r->txSlots[0].management&&!r->txSlots[0].eapol&&r->txSlots[0].primaryRate>=0x80);
        const unsigned flags=r->txSlots[0].image.control[7];
        printf("AR9287 indirect=%d notify-width=20 MHz, handled=%d AR_2040_0=%u AR_GI0=%u\n",
               indirect,handled,flags&1U,(flags>>1)&1U);
        assert(handled&&!(flags&1U));
        finishSingle(d);
        action[26]=1;
        assert(d.receiveHTManagement(action,27)&&s.txWide());
        action[26]=2;
        assert(!d.receiveHTManagement(action,27)&&s.txWide());
        d.stopPassiveRX("width-end");d.releasePassiveRX();
    }
}
