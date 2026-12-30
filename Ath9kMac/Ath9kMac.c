//
//  Ath9kMac.c
//  Ath9kMac
//
//  Created by jonas on 01/11/26.
//

#include <mach/mach_types.h>

kern_return_t Ath9kMac_start(kmod_info_t * ki, void *d);
kern_return_t Ath9kMac_stop(kmod_info_t *ki, void *d);

kern_return_t Ath9kMac_start(kmod_info_t * ki, void *d)
{
    return KERN_SUCCESS;
}

kern_return_t Ath9kMac_stop(kmod_info_t *ki, void *d)
{
    return KERN_SUCCESS;
}
