#pragma once
#include <stdint.h>
/* AR9287-specific sequence from Linux ar9002_hw_configpcipowersave and
 * ar9280PciePhy_clkreq_always_on_L1_9280 (ISC, see LICENSE-ATH9K).
 * Parent PCI config/ASPM policy is exclusively owned by IOPCIFamily. */
namespace Ath9k { namespace AR9287PCIePower {
struct Bus {void *ctx;bool (*read)(void *,uint32_t,uint32_t *);
    bool (*write)(void *,uint32_t,uint32_t);void (*delay)(void *,uint32_t);};
inline bool poison(uint32_t v){return v==0xffffffffU||v==0xdeadbeefU||v==0xbaadf00dU||v==0xfeeefeeeU;}
inline bool run(const Bus &b,bool sleep){
    if(!b.read||!b.write||!b.delay)return false;
    uint32_t wa=0,pm=0,value=0;
    if(!b.read(b.ctx,0x4004,&wa)||!b.read(b.ctx,0x4014,&pm)||poison(wa)||poison(pm))return false;
    if(sleep){
        const uint32_t next=wa&~0xc0U; // Linux AR9287 D3 hang workaround.
        const uint32_t nextPM=pm&~0x80000U;
        return b.write(b.ctx,0x4014,nextPM)&&b.read(b.ctx,0x4014,&value)&&value==nextPM&&
            b.write(b.ctx,0x4004,next)&&b.read(b.ctx,0x4004,&value)&&value==next;
    }
    const uint32_t serial[]={0x9248fd00,0x24924924,0xa8000019,0x13160820,
        0xe5980560,0xc01dcffd,0x1aaabe41,0xbe105554,0x00043007};
    // Serial/shift port: no speculative readback or inverse journal replay.
    for(auto v:serial)if(!b.write(b.ctx,0x4040,v))return false;
    if(!b.write(b.ctx,0x4044,0))return false;
    b.delay(b.ctx,1000);
    constexpr uint32_t awake=(0x004a050bU&~0x4000U)|0xc0U;
    return b.write(b.ctx,0x4004,awake)&&b.read(b.ctx,0x4004,&value)&&value==awake&&
        b.write(b.ctx,0x4014,pm|0x80000U)&&b.read(b.ctx,0x4014,&value)&&value==(pm|0x80000U);
}
} }
