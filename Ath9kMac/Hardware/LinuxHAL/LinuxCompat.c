#include "LinuxCompat.h"
#include <stdarg.h>
#ifdef KERNEL
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#else
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#endif

// IOMalloc/IOFree require the precise allocation length. Members of
// allocation lists and returned data are aligned for all HAL objects.
union SizeHeader {
    size_t bytes;
    uint64_t alignment[2];
};
struct ath_port_allocation {
    struct ath_port_allocation *next;
    uint64_t reserved;
};

void *ath_port_allocate(size_t size,bool zero)
{
    if (!size || size > SIZE_MAX-sizeof(union SizeHeader)) return NULL;
    const size_t bytes=size+sizeof(union SizeHeader);
#ifdef KERNEL
    union SizeHeader *p=IOMalloc(bytes);
#else
    union SizeHeader *p=malloc(bytes);
#endif
    if (!p) return NULL;
    p->bytes=bytes;
    if(zero)memset(p+1,0,size);
    return p+1;
}
void ath_port_free(void *ptr)
{
    if (!ptr) return;
    union SizeHeader *p=(union SizeHeader *)ptr-1;
#ifdef KERNEL
    IOFree(p,p->bytes);
#else
    free(p);
#endif
}
void *ath_port_devalloc(struct device *dev,size_t size,const void *src)
{
    if (size>SIZE_MAX-sizeof(struct ath_port_allocation)) return NULL;
    struct ath_port_allocation *p=ath_port_allocate(sizeof(*p)+size,src==NULL);
    if (!p) return NULL;
    p->next=dev->allocations;
    dev->allocations=p;
    if (src) memcpy(p+1,src,size);
    return p+1;
}
void ath_port_devfree(struct device *dev)
{
    while (dev->allocations) {
        struct ath_port_allocation *p=dev->allocations;
        dev->allocations=p->next;
        ath_port_free(p);
    }
}
void ath_port_delay(unsigned us)
{
#ifdef KERNEL
    IODelay(us);
#else
    (void)us;
#endif
}
uint64_t ath_port_monotonic_ns(void)
{
#ifdef KERNEL
    uint64_t ticks,ns;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks,&ns);
    return ns;
#else
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC,&time)!=0) return 0;
    return (uint64_t)time.tv_sec*1000000000U+(uint64_t)time.tv_nsec;
#endif
}
void ath_port_log(const char *format,...)
{
    char message[256];
    va_list args;
    va_start(args,format);
    vsnprintf(message,sizeof(message),format,args);
    va_end(args);
#ifdef KERNEL
    IOLog("Ath9kMac family HAL: %s\n",message);
#else
    fprintf(stderr,"Ath9kMac family HAL: %s\n",message);
#endif
}
int scnprintf(char *buffer,size_t length,const char *format,...)
{
    if (!length) return 0;
    va_list args;
    va_start(args,format);
    const int written=vsnprintf(buffer,length,format,args);
    va_end(args);
    return written>=(int)length?(int)length-1:written;
}
void ath_port_sort(void *base,size_t n,size_t size,int (*compare)(const void *,const void *))
{
    uint8_t *bytes=base;
    // Used for the five signed noise-floor history entries.
    for(size_t i=1;i<n;++i)
        for(size_t j=i;j>0&&compare(bytes+(j-1)*size,bytes+j*size)>0;--j)
            for(size_t k=0;k<size;++k){
                uint8_t *left=bytes+(j-1)*size+k,*right=left+size;
                const uint8_t tmp=*left;
                *left=*right;*right=tmp;
            }
}
