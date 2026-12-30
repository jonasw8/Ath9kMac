#ifndef ATH9K_LINUX_COMPAT_H
#define ATH9K_LINUX_COMPAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#include <sys/errno.h>
#else
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#endif

#if !defined(__x86_64__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Ath9k Linux HAL port requires a little-endian x86_64 host
#endif

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef uint16_t __le16, __be16;
typedef uint32_t __le32, __be32;
typedef uint64_t __le64, __be64;
typedef uint64_t dma_addr_t;
typedef int64_t ktime_t;
typedef unsigned gfp_t;
typedef int spinlock_t;
typedef struct { int counter; } atomic_t;

#ifndef __packed
#define __packed __attribute__((packed))
#endif
#ifndef __aligned
#define __aligned(n) __attribute__((aligned(n)))
#endif
#ifndef __printf
#define __printf(fmt, args) __attribute__((format(printf, fmt, args)))
#endif
#define __iomem
#define __force
#define __maybe_unused __attribute__((unused))
#define fallthrough __attribute__((fallthrough))
#define EXPORT_SYMBOL(symbol)
#define MODULE_AUTHOR(value)
#define MODULE_DESCRIPTION(value)
#define MODULE_LICENSE(value)
#define MODULE_PARM_DESC(name, value)
#define module_param_named(name, var, type, perm)
#define IS_ENABLED(option) 0
#define CONFIG_ATH9K_PCOEM 1
#define CONFIG_ATH9K_WOW 1
#define CONFIG_ATH9K_BTCOEX_SUPPORT 1
#define CONFIG_ATH9K_RFKILL 1

#ifndef BIT
#define BIT(n) (1UL << (n))
#endif
#define BIT_ULL(n) (1ULL << (n))
#define BITS_PER_LONG (8 * sizeof(unsigned long))
#define BITS_TO_LONGS(n) (((n) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#define DECLARE_BITMAP(name, size) unsigned long name[BITS_TO_LONGS(size)]
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define DIV_ROUND_UP(n,d) (((n) + (d) - 1) / (d))
#define GENMASK(high, low) (((~0UL) << (low)) & ((~0UL) >> (BITS_PER_LONG - 1 - (high))))
#define container_of(p, type, member) ((type *) ((char *) (p) - offsetof(type, member)))
#define struct_group(name, ...) struct { __VA_ARGS__ }
#define READ_ONCE(x) (*(volatile const typeof(x) *) &(x))
#define WRITE_ONCE(x, val) (*(volatile typeof(x) *) &(x) = (val))

#undef min
#undef max
#define min(x, y) ({ typeof(x) ax = (x); typeof(y) ay = (y); ax < ay ? ax : ay; })
#define max(x, y) ({ typeof(x) ax = (x); typeof(y) ay = (y); ax > ay ? ax : ay; })
#define min_t(t,x,y) min((t)(x),(t)(y))
#define max_t(t,x,y) max((t)(x),(t)(y))
#define clamp(x,l,h) min(max((x),(l)),(h))
#define clamp_t(t,x,l,h) clamp((t)(x),(t)(l),(t)(h))
#define swap(a,b) do { typeof(a) temp = a; a = b; b = temp; } while (0)
#undef abs
#define abs(x) ({typeof(x) n = (x); n < 0 ? -n : n;})
#define likely(x) (x)
#define unlikely(x) (x)
static inline bool ath_port_warn(bool condition) { return condition; }
#define WARN_ON(x) ath_port_warn(!!(x))
#define WARN_ON_ONCE(x) WARN_ON(x)
#define WARN(condition, ...) WARN_ON(condition)

static inline s32 sign_extend32(u32 value, unsigned bit) {
    const unsigned shift=31-bit;
    return ((s32)(value << shift)) >> shift;
}
static inline unsigned hweight8(u8 value) { return (unsigned)__builtin_popcount(value); }
static inline unsigned hweight32(u32 value) { return (unsigned)__builtin_popcount(value); }
static inline int test_bit(unsigned int bit, const unsigned long *p) { return !!(p[bit / BITS_PER_LONG] & BIT(bit % BITS_PER_LONG)); }
static inline void set_bit(unsigned int bit, unsigned long *p) { p[bit / BITS_PER_LONG] |= BIT(bit % BITS_PER_LONG); }
static inline void clear_bit(unsigned int bit, unsigned long *p) { p[bit / BITS_PER_LONG] &= ~BIT(bit % BITS_PER_LONG); }
static inline void assign_bit(unsigned int bit, unsigned long *p, bool value) { if(value) set_bit(bit,p); else clear_bit(bit,p); }
static inline bool test_and_set_bit(unsigned int bit, unsigned long *p) { const bool previous=test_bit(bit,p);set_bit(bit,p);return previous; }
static inline bool test_and_clear_bit(unsigned int bit, unsigned long *p) { const bool previous=test_bit(bit,p);clear_bit(bit,p);return previous; }
#define __set_bit set_bit
#define __clear_bit clear_bit
#define for_each_set_bit(bit,p,size) for ((bit)=0; (bit)<(size); ++(bit)) if (test_bit(bit,p))
static inline void bitmap_zero(unsigned long *p, unsigned n) { memset(p,0,BITS_TO_LONGS(n)*sizeof(*p)); }
static inline void atomic_set(atomic_t *a,int value) { a->counter=value; }
static inline void atomic_dec(atomic_t *a) { --a->counter; }
static inline bool atomic_inc_and_test(atomic_t *a) { return ++a->counter==0; }
static inline int atomic_read(const atomic_t *a) { return a->counter; }
static inline void atomic_inc(atomic_t *a) { ++a->counter; }
static inline int atomic_inc_return(atomic_t *a) { return ++a->counter; }
static inline int atomic_dec_return(atomic_t *a) { return --a->counter; }
#define spin_lock_bh(lock) ((void)(lock))
#define spin_unlock_bh(lock) ((void)(lock))
#define spin_lock_init(lock) ((void)(lock))

#define swab16(x) __builtin_bswap16(x)
#define swab32(x) __builtin_bswap32(x)
#define le16_to_cpu(x) ((u16)(x))
#define le32_to_cpu(x) ((u32)(x))
#define cpu_to_le16(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))
#define be16_to_cpu(x) swab16(x)
#define be32_to_cpu(x) swab32(x)
#define get_unaligned(p) ({ typeof(*(p)) copied; memcpy((void*)&copied,(p),sizeof(copied)); copied; })
static inline u16 get_unaligned_le16(const void *p) { u16 value;memcpy(&value,p,2);return value; }
static inline u32 get_unaligned_le32(const void *p) { u32 value;memcpy(&value,p,4);return value; }
static inline u16 get_unaligned_be16(const void *p) { return swab16(get_unaligned_le16(p)); }
static inline u32 get_unaligned_be32(const void *p) { return swab32(get_unaligned_le32(p)); }
static inline void put_unaligned_le16(u16 val, void *p) { memcpy(p,&val,2); }
static inline void put_unaligned_le32(u32 val, void *p) { memcpy(p,&val,4); }

void ath_port_delay(unsigned usec);
u64 ath_port_monotonic_ns(void);
void *ath_port_allocate(size_t size, bool zero);
void ath_port_free(void *ptr);
#define udelay(usec) ath_port_delay(usec)
#define mdelay(msec) ath_port_delay((msec)*1000U)
#define usleep_range(low,high) ath_port_delay(low)
#define jiffies ((unsigned long)(ath_port_monotonic_ns() / 1000000))
#define ktime_get_raw() ((ktime_t) ath_port_monotonic_ns())
#define ktime_us_delta(first,second) ktime_to_us((first)-(second))
#define ktime_to_us(value) ((value) / 1000)
#define ktime_sub(first,second) ((first) - (second))
#define msecs_to_jiffies(msec) ((unsigned long)(msec))
#define time_after(first,second) ((long)((second)-(first))<0)
#define time_before(first,second) time_after(second,first)
#define GFP_KERNEL 0
#define GFP_ATOMIC 0
#define kmalloc(size,flags) ath_port_allocate(size,false)
#define kzalloc(size,flags) ath_port_allocate(size,true)
#define kmalloc_objs(type,n) ath_port_allocate((n)*sizeof(type),false)
#define kzalloc_obj(type) ath_port_allocate(sizeof(type),true)
#define kcalloc(n,size,flags) ath_port_allocate((n)*(size),true)
#define kmemdup(src,n,flags) ath_port_duplicate(src,n)
struct ath_port_allocation;
struct device { struct ath_port_allocation *allocations; };
void *ath_port_devalloc(struct device *,size_t,const void *);
void ath_port_devfree(struct device *);
#define devm_kzalloc(dev, size, flags) ath_port_devalloc(dev,size,NULL)
#define devm_kmemdup_array(dev, data, n, size, flags) ath_port_devalloc(dev,(n)*(size),data)
#define kfree(ptr) ath_port_free(ptr)
static inline void *ath_port_duplicate(const void *src,size_t n) {
    void *dst=ath_port_allocate(n,false);
    if (dst)memcpy(dst,src,n);
    return dst;
}

#ifndef ETH_ALEN
#define ETH_ALEN 6
#endif
#define ETH_P_PAE 0x888e
#define ETH_FCS_LEN 4
static inline bool is_zero_ether_addr(const u8 *p) { return !(p[0]|p[1]|p[2]|p[3]|p[4]|p[5]); }
static inline bool is_valid_ether_addr(const u8 *p) { return !(p[0]&1)&&!is_zero_ether_addr(p); }
static inline void ether_addr_copy(u8 *dst,const u8 *src) { memcpy(dst,src,ETH_ALEN); }
static inline void eth_zero_addr(u8 *dst) { memset(dst,0,ETH_ALEN); }
// The port requires a valid address from EEPROM instead of assigning a random one.
static inline void eth_random_addr(u8 *dst) { eth_zero_addr(dst); }

enum nl80211_iftype {
    NL80211_IFTYPE_UNSPECIFIED, NL80211_IFTYPE_ADHOC, NL80211_IFTYPE_STATION,
    NL80211_IFTYPE_AP, NL80211_IFTYPE_MESH_POINT, NL80211_IFTYPE_OCB,
};
enum nl80211_dfs_regions { NL80211_DFS_UNSET };
enum rate_info_bw { RATE_INFO_BW_20=0, RATE_INFO_BW_40=3 };
#define RX_ENC_FLAG_SHORT_GI BIT(2)
#define RX_ENC_FLAG_STBC_SHIFT 4
struct timer_list { unsigned long unused; };
struct list_head { struct list_head *next, *prev; };
enum nl80211_band { NL80211_BAND_2GHZ, NL80211_BAND_5GHZ, NUM_NL80211_BANDS };
struct ieee80211_channel {
    enum nl80211_band band;
    u32 flags;
    u16 center_freq, hw_value;
    int max_power, max_reg_power, max_antenna_gain;
};
struct ieee80211_supported_band { struct ieee80211_channel *channels; int n_channels; };
struct ieee80211_conf { bool radar_enabled; };
struct ieee80211_hw { struct ieee80211_conf conf; void *priv; };
struct ieee80211_hdr;
struct ieee80211_vif;
struct ieee80211_sta;
struct ieee80211_key_conf;
struct regulatory_request;
struct cfg80211_chan_def;
struct wiphy;
struct sk_buff;
struct firmware { size_t size; const u8 *data; };
struct gpio_desc;
enum gpiod_flags { GPIOD_IN, GPIOD_OUT_LOW };
#define IS_ERR(ptr) ((uintptr_t)(ptr) >= (uintptr_t)-4095)
#define PTR_ERR_OR_ZERO(ptr) (IS_ERR(ptr) ? PTR_ERR(ptr) : 0)
#define PTR_ERR(ptr) ((long)(ptr))
#define ERR_PTR(err) ((void *)(intptr_t)(err))
#define gpiod_get_index(device, name, gpio, flags) ((void)(gpio), (void)(flags), (struct gpio_desc *)ERR_PTR(-ENODEV))
#define gpiod_set_consumer_name(desc, name) ((void)(desc), (void)(name))
#define gpiod_put(desc) ((void)(desc))
#define gpiod_get_value(desc) ((void)(desc), -ENODEV)
#define gpiod_set_value(desc, value) ((void)(desc), (void)(value))

#define WLAN_RC_PHY_CCK 0
#define WLAN_RC_PHY_OFDM 1
#define IEEE80211_MAX_FRAME_LEN 2352
#define IEEE80211_BAR_CTRL_TID_INFO_MASK 0xf000
void ath_port_log(const char *msg, ...);
#define dev_err(dev, ...) ((void)(dev), ath_port_log(__VA_ARGS__))
int scnprintf(char *buffer,size_t length,const char *format,...);
void ath_port_sort(void *base,size_t n,size_t size,int (*compare)(const void *,const void *));
#define sort(base,n,size,cmp,swapfn) ath_port_sort(base,n,size,cmp)
#define KERN_DEBUG ""
#define KERN_ERR ""
#define KERN_INFO ""
#define KERN_WARNING ""
#endif
