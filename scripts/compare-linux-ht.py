"""Compara a duração HT e os delimitadores com o código-fonte do Linux 2687c848e578."""
import os,sys,subprocess,tempfile,re,csv
from pathlib import Path
if not __debug__ or len(sys.argv)!=3:
    raise SystemExit("Uso sem -O: python3 scripts/compare-linux-ht.py RAIZ_LINUX DIRETORIO_DE_SAIDA")
root=Path(__file__).resolve().parents[1]
L=Path(sys.argv[1])/'drivers/net/wireless/ath/ath9k'
O=Path(sys.argv[2])
O.mkdir(parents=True,exist_ok=True)
x=(L/'xmit.c').read_text()
ah=(L/'ath9k.h').read_text()
main=(L/'main.c').read_text()
def function(src,name):
    found=re.search(r'(?m)^(?:static\s+)?(?:u8|int|u32)\s+'+name+r'\s*\([^;{}]+\)\s*\{',src)
    assert found,name
    level=1
    for i in range(found.end(),len(src)):
        if src[i]=='{':level+=1
        if src[i]=='}':level-=1
        if not level:return src[found.start():i+1]
    raise ValueError(name)
def macros(src,names):
    rows=[]
    for name in names.split():
        m=re.search(r'(?m)^#define\s+'+name+r'\b.*',src)
        assert m,name
        v=m[0];end=m.end()
        while v.rstrip().endswith('\\'):
            j=src.index('\n',end+1);v+=src[end:j];end=j
        rows.append(v)
    return '\n'.join(rows)+'\n'
linux=macros(x,'BITS_PER_BYTE OFDM_PLCP_BITS HT_RC_2_STREAMS L_STF L_LTF L_SIG HT_SIG HT_STF HT_LTF SYMBOL_TIME SYMBOL_TIME_HALFGI NUM_SYMBOLS_PER_USEC NUM_SYMBOLS_PER_USEC_HALFGI')
linux+=macros(ah,'ATH_AGGR_DELIM_SZ ATH_AGGR_MINPLEN ATH_AGGR_ENCRYPTDELIM ATH_AGGR_GET_NDELIM')
linux+=re.search(r'static u16 bits_per_symbol\[\]\[2\]\s*=\s*\{.*?\};',x,re.S)[0]+'\n'
linux+=function(x,'ath_pkt_duration')+'\n'+function(main,'ath9k_parse_mpdudensity')+'\n'+function(x,'ath_compute_num_delims')+'\n'
source=r'''
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include "HT20.hpp"
using u8=uint8_t;using u16=uint16_t;using u32=uint32_t;
using std::max;
#define DIV_ROUND_UP(a,b) (((a)+(b)-1)/(b))
#define AR_SREV_9580_10_OR_LATER(ah) false
enum {ATH9K_TXKEYIX_INVALID=255,ATH9K_HW_CAP_EDMA=1,AR_ENT_OTP_MIN_PKT_SIZE_DISABLE=1,
      IEEE80211_TX_RC_40_MHZ_WIDTH=1,IEEE80211_TX_RC_SHORT_GI=2};
struct ath_frame_info{int keyix;};
static ath_frame_info *get_frame_info(ath_frame_info *f){return f;}
struct HW {struct {int hw_caps;} caps; int ent_mode;};
struct ath_softc{HW *sc_ah;};
struct Node{int mpdudensity;};
struct ath_atx_tid{Node *an;};
struct ath_buf{ath_frame_info *bf_mpdu;struct {u8 idx,flags;} rates[1];};
'''+linux+r'''
int main(){
    puts("medida;mcs;MHz;giCurto;bytes;densidade;variante;linux;1.0.0;diferenca");
    for(unsigned i=0;i<24;++i)for(int w=0;w<=1;++w)for(int g=0;g<=1;++g)
    for(int len:{64,128,256,512,1200,1500,3000,8192}){
        int a=ath_pkt_duration(i,len,w,g,false),b=Ath9k::HT20::duration(128+i,len,g,w,false);
        printf("us;%u;%d;%d;%d;-;-;%d;%d;%d\n",i,w?40:20,g,len,a,b,b-a);
        if(len>1500)continue;
        for(int density=0;density<8;++density)for(int mode=0;mode<=2;++mode){
            HW hw={{mode==2},mode==2};ath_softc sc{&hw};Node node{ath9k_parse_mpdudensity(density)};
            ath_atx_tid tid{&node};ath_frame_info fi{mode==1?0:255};
            ath_buf bf{&fi,{{u8(i),u8(w+2*g)}}};
            int del=ath_compute_num_delims(&sc,&tid,&bf,len,mode==2);
            int local=Ath9k::HT20::delimiters(len,128+i,g,density,w,mode==1,mode==2);
            printf("delim;%u;%d;%d;%d;%d;%d;%d;%d;%d\n",i,w?40:20,g,len,density,mode,del,local,local-del);
        }
    }
}'''
with tempfile.TemporaryDirectory() as d:
    cpp=Path(d)/'ht.cpp';cpp.write_text(source)
    test=Path(d)/'ht'
    subprocess.run([os.getenv('CXX','c++'),'-std=c++17','-O2','-fsanitize=undefined','-fno-sanitize-recover=all','-I'+str(root/'Ath9kMac/Hardware/80211'),str(cpp),'-o',str(test)],check=True)
    output=subprocess.check_output([str(test)],text=True)
    (O/'HT.csv').write_text(output,encoding='utf-8-sig')
    rows=list(csv.DictReader(output.splitlines(),delimiter=';'))
    for key in ('us','delim'):
        for ns in (1,2,3):
            selected=[int(r['diferenca']) for r in rows if r['medida']==key and 1+int(r['mcs'])//8==ns]
            print(key,ns,len(selected),'iguais',selected.count(0),'menor',min(selected),'maior',max(selected))
    if len(rows)!=14592 or any(int(r["diferenca"]) for r in rows):
        raise SystemExit("Valores divergentes ou matriz incompleta. Confira HT.csv.")
    print("1.0.0: all 14592 duration and delimiter comparisons matched Linux")
