#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
namespace T=Ath9k::AR9002TX;
struct Model {
    std::map<uint32_t,uint32_t> regs;
    std::vector<uint32_t> writes;
    unsigned reads=0,failRead=0,failWrite=0,delay=0;
    bool normal=false,quiet=true,mutateOnFailure=false,enabledStuck=false,revive=false;
    Model(){regs[0x0a00]=1;regs[0x8120]=0x842;regs[0x8048]=0x4200003e;regs[0x10f0]=0x1234;}
    static bool read(void *ctx,uint32_t off,uint32_t *value){
        auto &m=*static_cast<Model *>(ctx);if(++m.reads==m.failRead)return false;
        *value=m.regs[off];return true;
    }
    static bool write(void *ctx,uint32_t off,uint32_t value){
        auto &m=*static_cast<Model *>(ctx);m.writes.push_back(off);
        assert(off==0x0880||T::abortMask(off));
        const bool fault=m.writes.size()==m.failWrite;
        if(fault&&!m.mutateOnFailure)return false;
        if(T::abortMask(off))assert(!((m.regs[off]^value)&~T::abortMask(off)));
        m.regs[off]=value;
        if(off==0x0880&&value&&m.normal)m.regs[0x0840]=m.regs[0x0a00]=0;
        if(m.quiet&&(m.regs[0x0880]&1)&&
            (m.regs[0x8120]&T::abortMask(0x8120))==T::abortMask(0x8120)&&
            (m.regs[0x8048]&T::abortMask(0x8048))&&(m.regs[0x10f0]&T::abortMask(0x10f0))){
            m.regs[0x0a00]=0;if(!m.enabledStuck)m.regs[0x0840]=0;
        }
        if(m.revive&&off==0x0880&&!value)m.regs[0x0a00]=1;
        return !fault;
    }
    static void wait(void *ctx,uint32_t us){static_cast<Model *>(ctx)->delay+=us;}
    T::Bus bus(){return {this,read,write,nullptr,wait};}
    void restored()const{assert(regs.at(0x8120)==0x842&&regs.at(0x8048)==0x4200003e&&regs.at(0x10f0)==0x1234);}
};
int main(){
    {
        Model m;m.normal=true;m.regs[0x0840]=1;T::StopReport s;
        assert(T::stop(m.bus(),&s)&&!s.quietAttempted&&!s.failedOffset);
        assert(m.writes.size()==2&&!m.regs[0x0880]);m.restored();
    }
    Model reference;T::StopReport good;
    // The real report has TXE=0 and Q_STS=1. TXE alone is not ownership proof.
    assert(!T::idle(reference.bus())&&T::stop(reference.bus(),&good));
    assert(good.quietAttempted&&good.quietSucceeded&&good.quietRestored);
    assert(!good.failedOffset&&good.normalPolls==10&&good.abortPolls==1);
    assert(reference.delay==900&&!reference.regs[0x0880]);reference.restored();
    // Every read/write position in the actual forced-stop path is a possible
    // transport fault. Include stores which mutate before reporting failure.
    const unsigned reads=reference.reads-2; // independent idle() probe above
    const unsigned writes=static_cast<unsigned>(reference.writes.size());
    unsigned injected=0;
    for(unsigned read=1;read<=reads;++read){
        Model m;m.failRead=read;T::StopReport s;
        assert(!T::stop(m.bus(),&s)&&s.failedOffset&&!s.quietSucceeded&&!T::resettablePending(s));++injected;
    }
    for(unsigned write=1;write<=writes;++write)for(bool mutate:{false,true}){
        Model m;m.failWrite=write;m.mutateOnFailure=mutate;T::StopReport s;
        assert(!T::stop(m.bus(),&s)&&s.failedOffset&&!s.quietSucceeded&&!T::resettablePending(s));++injected;
    }
    {
        Model m;m.quiet=false;T::StopReport s;
        assert(!T::stop(m.bus(),&s)&&T::resettablePending(s));m.restored();
        assert(s.pendingTimedOut&&s.abortPolls==1000&&m.delay==5895&&m.regs[0x0880]==1);
        assert(s.lastEnabled==0&&s.lastPending==1);
        Model live;live.quiet=false;live.regs[0x0840]=1;
        assert(!T::stop(live.bus(),&s)&&!T::resettablePending(s));live.restored();
    }
    {
        // A restoration fault following a pending timeout must not inherit
        // eligibility from that first timeout and authorize a hardware reset.
        Model m;m.quiet=false;m.failWrite=5;T::StopReport s;
        assert(!T::stop(m.bus(),&s)&&s.pendingTimedOut&&!s.quietRestored&&!T::resettablePending(s));
    }
    {
        Model m;m.regs[0x0a00]=0xdeadbeef;T::StopReport s;
        assert(!T::stop(m.bus(),&s)&&!s.quietAttempted&&!T::resettablePending(s));
    }
    {
        Model m;m.revive=true;T::StopReport s;
        assert(!T::stop(m.bus(),&s)&&m.regs[0x0880]==1&&!T::resettablePending(s));
    }
    std::printf("TX queue stop: physical TXE=0/pending=1 signature, Linux quiet masks/restore, bounded timeout, stale-ownership/poison guards and %u injected transport faults passed\n",injected);
}
