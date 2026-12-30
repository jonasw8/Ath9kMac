#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include "linux_reference/AR9002TXReference.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
namespace T=Ath9k::AR9002TX;
namespace L=LinuxTXReference;
int main(){
 unsigned cases=0;
 const uint8_t codes[]={0x1b,0x1a,0x19,0x18,0x0b,0x0f,0x0a,0x0e,0x09,0x0d,0x08,0x0c};
 for(unsigned length=24;length<=2048;length+=17)for(auto rate:codes)for(unsigned noack=0;noack<2;++noack){
  T::Parameters p;p.length=uint16_t(length);p.bufferDMA=0x40000;p.rate=rate;p.noACK=noack;p.power=uint8_t(length%64);p.tries=uint8_t(length%15+1);
  T::Descriptor ours;assert(T::build(ours,p));L::ar5416_desc expected={};L::ath_hw hw;L::ath_tx_info info={};
  info.is_first=info.is_last=true;info.buf_addr[0]=p.bufferDMA;info.buf_len[0]=p.length;info.pkt_len=p.length+4;
  info.flags=ATH9K_TXDESC_INTREQ|ATH9K_TXDESC_CLRDMASK|(noack?ATH9K_TXDESC_NOACK:0);
  info.keyix=0xff;info.txpower[0]=p.power;info.rates[0].Tries=p.tries;info.rates[0].Rate=rate;info.rates[0].ChSel=3;
  L::ar9002_set_txdesc(&hw,&expected,&info);assert(!memcmp(&ours,&expected,sizeof(ours)));++cases;
 }
 std::printf("Linux original ar9002_set_txdesc: %u complete descriptor images matched\n",cases);
}
