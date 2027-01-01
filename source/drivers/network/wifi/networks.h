#ifndef NATIVE_WLAN_NETWORKS
#define NATIVE_WLAN_NETWORKS
// Only printable names reach the desktop. Never emit beacon data on SSH.
enum { WLAN_LIMIT=32 };
typedef struct {char name[33];unsigned channel,privacy;
    uint8_t ap[6],rsn[96],rsn_len,dtim,dtim_count;
    unsigned bi,caps,stamp;
    uint64_t tsf;
} WlanEntry;
static struct {WlanEntry list[WLAN_LIMIT];unsigned count,selected;int top;} wlan;
enum { WIFI_VERIFY,WIFI_BOOT,WIFI_SCAN,WIFI_UI_SCAN };
static void wifi_load(int);
#endif
