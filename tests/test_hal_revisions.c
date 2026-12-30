#include <stdlib.h>
#define main hal_suite
#include "test_multifamily_hal.c"
#undef main
#include "../Ath9kMac/Hardware/LinuxHAL/OspreyProfile.h"
static void rejectBadProfile(void){
    static struct ath_hw chip;
    for(unsigned mode=1;mode<=4;++mode){
        chip.macIniMode=mode;chip.macIniCount=0;chip.macIniMismatch=0;
        for(unsigned j=0;j<ARRAY_SIZE(ospreyProfile);++j){
            const unsigned index=(j==3?4:j==4?3:j);
            observe_osprey(&chip,ospreyProfile[index].address,
                           ospreyProfile[index].values[mode-1]^(j==12?1U:0U));
        }
        assert(chip.macIniCount==21&&chip.macIniMismatch==(BIT(3)|BIT(4)|BIT(12)));
        observe_osprey(&chip,ospreyProfile[0].address,ospreyProfile[0].values[mode-1]);
        assert(chip.macIniCount==22&&(chip.macIniMismatch&1));
        chip.macIniMode=0;chip.macIniCount=0;chip.macIniMismatch=0;
        observe_osprey(&chip,ospreyProfile[0].address,0);
        assert(chip.macIniMismatch==1);
    }
}
int main(int argc,char **argv){
    assert(argc==4);
    unsigned id=strtoul(argv[1],NULL,16);
    for (unsigned i=0;i<ARRAY_SIZE(chips);i++)if(chips[i].product==id){
        struct Chip c=chips[i];
        if(id==0x0030)rejectBadProfile();
        c.revision=atoi(argv[2]);
        if(atoi(argv[3])==0)checkChip(c);
        else if(dualBand(c))check5GHz(c,atoi(argv[3])==2);
        else return 42;
        return 0;
    }
    return 43;
}
