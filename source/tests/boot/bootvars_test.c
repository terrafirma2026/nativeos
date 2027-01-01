// Exercise the live boot-variable adapter with in-memory EFI services only.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "network/wire.h"
#include "filesystem/volume.h"
#include "core/engine.h"
#include "core/timers/tsc.h"
#include "core/io.h"

static unsigned inside,calls,turns,writes;
static int firmware_enter(void){
    assert(!inside&&(!io_checkpoint||calls==turns));
    inside=1;
    return 1;
}
static void firmware_leave(int irq){assert(inside&&irq);inside=0;}
#include "boot/x86/efi/bootvars.h"

static void checkpoint(void *owner){
    assert(!inside&&owner==&boot_global&&calls==turns+1);
    turns++;
}
static void completed(unsigned count,unsigned changes){
    assert(!inside&&calls==count&&turns==count&&writes==changes);
    calls=turns=writes=0;
}
typedef struct {UINT8 data[128];UINTN size;UINT32 attr;} Variable;
static Variable order,next;
static int reject_write,ignore_write;
static int named(const CHAR16 *name,const CHAR16 *expected){
    while(*expected&&*expected==*name){name++;expected++;}
    return *expected==*name;
}
static Variable *boot_variable(CHAR16 *name){
    if(named(name,L"BootOrder"))return &order;
    assert(named(name,L"BootNext"));
    return &next;
}
static EFI_STATUS EFIAPI get(CHAR16 *name,EFI_GUID *guid,UINT32 *attr,UINTN *size,VOID *data){
    assert(inside&&guid==&boot_global);
    calls++;
    Variable entry={{1,0},2,7},*v=&entry;
    if(named(name,L"Boot0001")||named(name,L"BootABCD"))entry.size=6;
    else if(named(name,L"Boot0002")){entry.size=6;entry.data[0]=0;}
    else if(named(name,L"BootFFFF"))return EFI_NOT_FOUND;
    else if(!named(name,L"BootCurrent"))v=boot_variable(name);
    if(!v->size)return EFI_NOT_FOUND;
    UINTN cap=*size;*size=v->size;
    if(cap<v->size)return EFI_BUFFER_TOO_SMALL;
    if(attr)*attr=v->attr;
    memcpy(data,v->data,v->size);
    return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI set(CHAR16 *name,EFI_GUID *guid,UINT32 attr,UINTN size,VOID *data){
    assert(inside&&guid==&boot_global&&attr==(size?7u:0u));
    calls++;writes++;
    Variable *v=boot_variable(name);
    assert(size<=sizeof v->data);
    if(reject_write)return EFI_WRITE_PROTECTED;
    if(!ignore_write){
        v->size=size;v->attr=attr;
        if(size)memcpy(v->data,data,size);
    }
    return EFI_SUCCESS;
}
static EFI_RUNTIME_SERVICES runtime={.GetVariable=get,.SetVariable=set};
EFI_RUNTIME_SERVICES *RT;

int main(void){
    UINT8 b[8],ids[]={1,0,0xcd,0xab},dup[]={1,0,1,0},inactive[]={2,0},absent[]={255,255};
    UINT32 attr;
    assert(lab_boot_read(2,0,b,sizeof b,&attr)==-2&&lab_boot_write(1,ids,2)==3);
    RT=&runtime;runtime.GetVariable=NULL;
    assert(lab_boot_read(2,0,b,sizeof b,&attr)==-2&&lab_boot_write(1,ids,2)==3);
    completed(0,0);
    runtime.GetVariable=get;
    assert(lab_boot_read(2,0,b,sizeof b,&attr)==2&&u16le(b)==1&&attr==7);
    assert(!inside&&calls==1&&!turns);
    calls=0;io_checkpoint=checkpoint;
    assert(lab_boot_read(3,0xffff,b,sizeof b,&attr)==-1);
    assert(lab_boot_read(3,1,b,2,&attr)==-2);
    completed(2,0);
    puts("PASS absent EFI readers, optional startup checkpoint and one turn after each firmware exit");

    assert(lab_boot_write(0,ids,3)==1&&lab_boot_write(1,ids,4)==1);
    assert(lab_boot_write(0,dup,4)==2&&lab_boot_write(1,inactive,2)==2);
    assert(lab_boot_write(1,absent,2)==2);
    completed(4,0);
    assert(!lab_boot_write(0,ids,4)&&order.size==4&&!memcmp(order.data,ids,4));
    completed(5,1);
    runtime.SetVariable=NULL;
    assert(!lab_boot_write(0,ids,4)&&!lab_boot_write(1,NULL,0));
    assert(lab_boot_write(1,ids,2)==3);
    completed(6,0);
    puts("PASS boot order validation, live readback, unchanged values and unavailable EFI writer");

    runtime.SetVariable=set;reject_write=1;
    assert(lab_boot_write(1,ids,2)==3);completed(3,1);
    reject_write=0;ignore_write=1;
    assert(lab_boot_write(1,ids,2)==4);completed(4,1);
    ignore_write=0;
    assert(!lab_boot_write(1,ids,2)&&next.size==2&&u16le(next.data)==1);
    completed(4,1);
    ignore_write=1;
    next.attr=3;
    assert(lab_boot_write(1,ids,2)==4);completed(4,1);
    assert(lab_boot_write(1,ids+2,2)==4);completed(4,1);
    assert(lab_boot_write(1,NULL,0)==4);completed(3,1);
    ignore_write=0;
    assert(!lab_boot_write(1,NULL,0)&&!next.size);completed(3,1);
    puts("PASS BootNext write protection, ignored writes, verified updates and verified deletion");
}
