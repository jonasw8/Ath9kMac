#include "../Ath9kMac/Hardware/Families/AR9002/AR9002NoiseFloor.hpp"
#include <cassert>
#include <cstdio>
#include <map>
namespace N=Ath9k::AR9002NoiseFloor;
struct Model {
    std::map<uint32_t,uint32_t> regs;
    unsigned writes=0,delays=0;
    uint32_t poison=0,failWrite=0;
    static bool read(void *p,uint32_t off,uint32_t *v){auto &m=*static_cast<Model *>(p);
        *v=off==m.poison?0xdeadbeef:m.regs[off];return true;}
    static bool write(void *p,uint32_t off,uint32_t v){auto &m=*static_cast<Model *>(p);
        ++m.writes;if(off==m.failWrite)return false;m.regs[off]=v;return true;}
    static void wait(void *p,uint32_t){++static_cast<Model *>(p)->delays;}
    N::Bus bus(){return {this,read,write,wait};}
};
int main(){
    Model m;m.regs[N::kAGC]=0xc8000;m.regs[N::kCCA0]=0x12345000;m.regs[N::kCCA1]=0x56789000;
    const int16_t median[2]={-115,-112};N::PeriodicLoad s;
    assert(N::beginPeriodicLoad(m.bus(),median,1000,s)==N::Result::OK&&s.pending);
    const auto writes=m.writes;
    for(uint64_t now:{1001U,1020U,1249U})assert(N::pollPeriodicLoad(m.bus(),now,s)==N::LoadProgress::Pending);
    for(uint64_t now:{1250U,2000U,31000U})assert(N::pollPeriodicLoad(m.bus(),now,s)==N::LoadProgress::Deferred);
    assert(s.pending&&s.deferred&&!s.report.loaded&&m.writes==writes&&!m.delays);
    assert((m.regs[N::kCCA0]&511U)==N::packNF(-115)&&(m.regs[N::kCCA1]&511U)==N::packNF(-112));
    assert(N::beginPeriodicLoad(m.bus(),median,31000,s)==N::Result::InvalidInput);
    m.regs[N::kAGC]&=~N::kNF;
    assert(N::pollPeriodicLoad(m.bus(),31020,s)==N::LoadProgress::Complete);
    assert(!s.pending&&s.report.loaded&&s.report.maxCCAProgrammed&&s.report.started&&!m.delays);
    assert((m.regs[N::kCCA0]&511U)==N::packNF(-50));
    assert((m.regs[N::kAGC]&(N::kNF|N::kEnableNF|N::kNoUpdateNF))==(N::kNF|N::kEnableNF|N::kNoUpdateNF));
    assert((m.regs[N::kCCA0]&~511U)==(0x12345000U&~511U));
    for(uint32_t off:{N::kCCA0,N::kCCA1,N::kAGC}){
        Model bad;bad.failWrite=off;N::PeriodicLoad state;
        assert(N::beginPeriodicLoad(bad.bus(),median,1,state)==N::Result::WriteFailure&&!state.pending);
    }
    Model poison;assert(N::beginPeriodicLoad(poison.bus(),median,100,s)==N::Result::OK);
    poison.poison=N::kAGC;assert(N::pollPeriodicLoad(poison.bus(),101,s)==N::LoadProgress::ReadFailure);
    poison.poison=0;assert(N::pollPeriodicLoad(poison.bus(),99,s)==N::LoadProgress::InvalidTime);
    std::puts("Periodic NF: nonblocking load survives 1 ms/250 ms/30 s delays; no maxCCA=-50 until NF clears, late completion/start-no-update, duplicate start, poison/write/time guards passed");
}
