#include "EthernetFrontendFixture.hpp"
enum class Mode { Stalled, Native, Delayed, Failure, Invalid, Replaced, Disabled, VeryLate, Partial };
static void check(bool native,Mode mode){
    Ath9kPCIDevice d;(void)ready(d);Ath9kEthernetController n;n.bind(&d);
    d.setProperty("Ath9kNativeRX",native);
    d.setProperty("Ath9kRepairRXStats",mode!=Mode::Disabled);
    assert(n.start(&d)&&n.enable(n._interface)==0);n.link(&n,true);
    modelBSDPackets=modelBSDBytes=statIncrementCalls=0;fixtureIndex=13;
    familyIgnoresStats=ignoreDirectStats=mode!=Mode::Native;
    failStatIncrement=mode==Mode::Failure;
    const auto send=[&](unsigned count){
        uint8_t wire[64]={};wire[12]=8;
        for(unsigned i=0;i<count;++i)assert(n.receive(&n,wire,sizeof(wire)));
        n.flush(&n);assert(!n._rxPending&&!ifnetRefs);
    };
    const auto sample=[&](unsigned ms){nowMs+=ms;n.publish(&n);assert(!ifnetRefs);};
    if(!native){inputError=22;send(3);inputError=0;assert(!n._rxSubmitted);}
    send(31);sample(1);sample(4000);sample(4000);assert(!statIncrementCalls);
    send(1);sample(1);sample(1000);assert(!statIncrementCalls);
    if(mode==Mode::Delayed){modelBSDPackets=32;modelBSDBytes=32*64;}
    if(mode==Mode::Partial)modelBSDBytes=64;
    if(mode==Mode::Invalid)failBSDStats=true;
    if(mode==Mode::Replaced)fixtureIndex=14;
    send(8);sample(2000);
    if(mode==Mode::Stalled||mode==Mode::VeryLate||mode==Mode::Failure){
        assert(n._rxAccounting.forwardOnly&&!statIncrementCalls&&!n._rxBSDPackets);
        if(mode==Mode::VeryLate){
            // Kernel posted the full first 40 packets after stall detection.
            modelBSDPackets=40;modelBSDBytes=40*64;
            sample(1000);assert(n._rxBSDPackets==40&&!statIncrementCalls);
        }
        inputError=22;send(2);inputError=0;
        assert(!statIncrementCalls&&n._rxSubmitted==40);
        ignoreDirectStats=false;
        send(8);sample(1);sample(4000);
        if(mode==Mode::Failure){
            assert(statIncrementCalls==1&&n._rxBSDCorrectionFailures==1&&!n._rxBSDPackets);
            assert(n._rxAccounting.stopped&&!n._rxAccounting.forwardOnly);
            send(2);sample(4000);assert(statIncrementCalls==1);
        }else{
            const unsigned total=mode==Mode::VeryLate?48:8;
            assert(statIncrementCalls==1&&n._rxBSDPackets==total&&n._rxBSDBytes==total*64);
            assert(n._rxBSDCorrectedPackets==8&&n._rxBSDCorrectedBytes==512);
            assert(n._rxSubmitted==48);
        }
    }else{
        assert(!statIncrementCalls);
        if(mode==Mode::Native)assert(n._rxBSDPackets==40&&n._rxBSDBytes==2560);
        if(mode==Mode::Invalid)assert(!n._rxBSDStatsValid);
        if(mode==Mode::Partial)assert(!strcmp(n._rxAccounting.reason,"bsd-partial-or-reset"));
    }
    familyIgnoresStats=ignoreDirectStats=failStatIncrement=failBSDStats=false;
    n.stop(&d);n.free();d.stopPassiveRX("rx-bsd-test");d.releasePassiveRX();
}
int main(){
    for(bool native:{true,false})for(auto mode:{Mode::Stalled,Mode::VeryLate,Mode::Native,Mode::Delayed,Mode::Failure,
        Mode::Invalid,Mode::Replaced,Mode::Disabled,Mode::Partial})check(native,mode);
    puts("BSD RX: stalled native and direct handoffs, delayed/partial updates, identity and error guards passed");
}
