// TinyCC is a system component. Its two RV64 images are pinned to this
// Native build, independent of the downloadable NCAT manifest.
#ifndef NATIVE_STORE_COMPILER_H
#define NATIVE_STORE_COMPILER_H
#include "tiny.h"
#include "dev/tiny/unpack.h"
#define TINY_DIR STORE_DIR "/tinycc"
#define TINY_FILE TINY_DIR "/compiler.pkg"

// Only the selected guest enters the existing interpreter allocation.
// Verify the private copy before execution. Closing the handle first lets
// the compiler finish even if the user removes the package during a yield.
static const char *tiny_load(unsigned char *dst,int cross){
    if(!tiny_installed)return "Install TinyCC from Store.";
    if(store_busy||!ws_idle())return "Workspace busy. Try again.";
    unsigned h,a[3],n=0,size=cross?TINY_X64_BYTES:TINY_RV_BYTES;
    if(ws_open(TINY_FILE,1,&h))return "Cannot open TinyCC. Reinstall from Store.";
    int ok=!ws_stat(NULL,h,a)&&!a[2]&&a[0]==TINY_PACKAGE_BYTES&&
        !ws_io(h,0,cross?TINY_RV_BYTES:0,dst,size,&n)&&n==size;
    if(ws_close(h)||!ok)return "Cannot read TinyCC. Reinstall from Store.";
    if(!firmware_sha256(dst,size,cross?tiny_x64_digest:tiny_rv_digest)){
        tiny_installed=0; // Enable Install to repair the damaged package.
        return "TinyCC verification failed. Reinstall from Store.";
    }
    return NULL;
}

// The directory records that initial setup has run. An empty directory
// represents an explicit removal. Never rebuild the file on every boot.
static int tiny_change(int remove){
    unsigned a[3];
    int rc=ws_stat(TINY_FILE,0,a);
    if(rc!=2&&(rc||(a[1]&0170000)!=0100000))
        return store_message("Cannot access the TinyCC package.",0);
    if(remove){
        if(!store_folder(STORE_DIR)||!store_folder(TINY_DIR)||(!rc&&ws_change(13,TINY_FILE,NULL)))
            return store_message("Cannot remove TinyCC.",0);
        tiny_installed=0;
        return store_message("TinyCC removed. Reinstall offline from Store.",1);
    }
    uint64_t total,free_bytes;
    if(volume_space(0,&total,&free_bytes)&&free_bytes<TINY_PACKAGE_BYTES)
        return store_message("Not enough space for TinyCC.",0);
    // Store compares staged bytes in chunks. Only the unpacked pair needs pages.
    uint64_t base=pages_get((TINY_PACKAGE_BYTES+4095)/4096,0);
    if(!base)return store_message("No memory to install TinyCC.",0);
    uint8_t *data=(uint8_t *)(uintptr_t)base;
    int ok=tiny_unpack(data,TINY_PACKAGE_BYTES,tiny_seed,sizeof tiny_seed)&&
        firmware_sha256(data,TINY_PACKAGE_BYTES,tiny_digest)&&
        store_folder(STORE_DIR)&&store_folder(TINY_DIR)&&
        store_write(TINY_FILE,data,TINY_PACKAGE_BYTES,!rc);
    pages_put(base);
    if(!ok)return store_message("TinyCC installation failed. Retry from Store.",0);
    tiny_installed=1;
    return store_message("TinyCC installed. Open Notepad and choose Run.",1);
}
// Upgrade only the published 21.15 compiler. Leave missing packages
// removed, and leave custom or damaged files for explicit Store repair.
enum { TINY_PREVIOUS_BYTES=316176 };
static int tiny_previous(void){
    static const uint8_t digest[32]={
        0xa6,0xe1,0xdf,0x84,0x60,0x95,0xec,0x37,0x50,0x52,0x22,0xea,0x7f,0xc4,0xd2,0x74,
        0xbe,0x73,0x24,0x76,0xbc,0xc1,0x53,0x96,0x78,0x9a,0x31,0xf3,0x49,0xcb,0xf6,0x95};
    uint64_t base=pages_get((TINY_PREVIOUS_BYTES+4095)/4096,0);
    if(!base)return 0;
    uint8_t *data=(uint8_t *)(uintptr_t)base;
    int match=store_read(TINY_FILE,data,TINY_PREVIOUS_BYTES)==TINY_PREVIOUS_BYTES&&
        firmware_sha256(data,TINY_PREVIOUS_BYTES,digest);
    pages_put(base);
    return match;
}
static int tiny_restore(void){
    unsigned a[3];
    tiny_installed=0;
    int rc=ws_stat(TINY_DIR,0,a);
    if(rc==2)return store_action(STORE_TINYCC,1);
    if(rc||(a[1]&0170000)!=0040000)return store_message("Cannot access the TinyCC folder.",0);
    rc=ws_stat(TINY_FILE,0,a);
    if(rc==2)return 1;
    if(!rc&&!a[2]&&(a[1]&0170000)==0100000&&a[0]==TINY_PREVIOUS_BYTES&&tiny_previous())
        return store_action(STORE_TINYCC,1);
    if(rc||a[2]||a[0]!=TINY_PACKAGE_BYTES||(a[1]&0170000)!=0100000)
        return store_message("Install TinyCC to repair the compiler package.",0);
    tiny_installed=1;
    return 1;
}
#endif
