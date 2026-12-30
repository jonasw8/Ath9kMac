// Exercise the production reorder template in userspace, with a negotiated window.
#include "../Ath9kMac/Hardware/80211/RXReorder.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using Ordered = std::vector<unsigned>;
static void collect(void *opaque,const uint8_t *p,size_t){
    static_cast<Ordered *>(opaque)->push_back(Ath9k::HT20::le16(p+22)>>4);
}
int main(){
    auto r=std::make_unique<Ath9k::RXReorder::State>();
    unsigned total=0;
    for(unsigned win:{16U,64U})for(unsigned tid=0;tid<8;++tid)for(unsigned head:{100U,4095U}){
        for(unsigned test:{0U,1U,2U}){
            Ordered seen;
            const auto old=r->old,gaps=r->gaps;
            assert(r->start(tid,(head+4095U)&4095U,win));
            auto frame=[&](unsigned sequence,unsigned at){
                uint8_t p[64]={0x88,2};p[4]=2;p[10]=4;p[24]=uint8_t(tid);
                Ath9k::HT20::put16(p+22,uint16_t((sequence&4095U)<<4));
                assert(r->accept(tid,p,sizeof p,at,&seen,collect));
                r->expireTID(tid,at,&seen,collect);
            };
            frame(head+4095U,999);
            assert(seen.size()==1);seen.clear();
            frame(head+(test==2?1:2),1000);
            frame(head+(test==2?2:1),1090);
            assert(seen.empty());
            if(test==1)frame(head,1095);
            r->expireTID(tid,1110,&seen,collect);
            const auto count=seen.size();
            if(test!=1)frame(head,1120);
            assert(count==(test==2?2U:test==1?3U:0U));
            const unsigned skipped=test==2?1U:0U;
            assert(r->old-old==skipped&&r->gaps-gaps==skipped);
            assert(seen.size()==3-skipped);
            for(unsigned k=0;k<seen.size();++k)assert(seen[k]==((head+k+skipped)&4095U));
            ++total;
            r->stop(tid);
        }
    }
    assert(total==96);
    std::puts("b7: 96 RX sequences passed (reverse arrival, late gap, legitimate timeout, 12-bit wrap)");
}
