#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
namespace T=Ath9k::AR9002TX;
struct Hardware {
    uint32_t config=0x00020015,enabled=0,pending=0;
    unsigned writes=0;bool poison=false,drop=false,fail=false;
    static bool read(void *p,uint32_t off,uint32_t *value){auto &h=*static_cast<Hardware *>(p);
        *value=off==T::kTXCFG?(h.poison?0xffffffffU:h.config):off==0x0840?h.enabled:off==0x0a00?h.pending:0;return true;}
    static bool write(void *p,uint32_t off,uint32_t value){auto &h=*static_cast<Hardware *>(p);
        assert(off==T::kTXCFG&&!h.enabled&&!h.pending);++h.writes;if(h.fail)return false;
        if(!h.drop)h.config=value;
        return true;}
    T::Bus bus(){return {this,read,write,nullptr,nullptr};}
};
int main(){
    Hardware h;T::FIFOState s;assert(T::configureFIFO(h.bus(),s));
    assert(h.config==0x00020085&&s.level==8&&s.programmed&&s.programs==1&&!s.adjustments);
    for(uint32_t flags:{4U,0x10000U,0x20000U,0x30004U}){
        T::Descriptor ds;ds.status[9]=1;ds.status[1]=flags;
        const auto c=T::complete(ds);assert(c.done&&c.errors==flags);
        T::observeUnderrun(s,c);
    }
    assert(s.underrunCompletions==4&&s.fifoUnderruns==2&&s.dataUnderruns==2&&s.delimiterUnderruns==2&&s.pending==6);
    h.enabled=1;const auto writes=h.writes;assert(!T::configureFIFO(h.bus(),s)&&h.writes==writes&&s.level==8&&s.pending==6);
    h.enabled=0;assert(T::configureFIFO(h.bus(),s)&&s.level==14&&s.adjustments==6);
    T::Completion ack;ack.done=ack.acked=true;ack.errors=4;T::observeUnderrun(s,ack);assert(!s.pending);
    ack.errors=0x30000;T::observeUnderrun(s,ack);assert(s.pending==2);
    ack.done=false;T::observeUnderrun(s,ack);ack.done=ack.corrupt=true;T::observeUnderrun(s,ack);assert(s.pending==2);
    ack.corrupt=false;ack.acked=false;
    for(unsigned i=0;i<100;++i)T::observeUnderrun(s,ack);
    assert(s.level+s.pending==63&&s.atLimit);
    assert(T::configureFIFO(h.bus(),s)&&s.level==63&&h.config==0x000203f5);
    T::observeUnderrun(s,ack);assert(!s.pending&&s.level==63);
    h.config=0x00020015;assert(T::configureFIFO(h.bus(),s)&&h.config==0x000203f5); // reset restoration
    for(unsigned fault=0;fault<3;++fault){Hardware bad;T::FIFOState state;
        bad.poison=fault==0;bad.drop=fault==1;bad.fail=fault==2;
        assert(!T::configureFIFO(bad.bus(),state)&&!state.programmed&&state.failures==1&&state.level==8&&!state.programs);
        assert(bad.writes==(fault==0?0U:1U));}
    std::puts("AR9287 TX FIFO: Linux 512B default/4032B cap, all underrun flags, idle-only RMW, readback faults and learned reset restoration passed");
}
