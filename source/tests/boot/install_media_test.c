// Simulate short reads and growth between metadata lookup and read.
#include <assert.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "boot/x86/efi/provision.h"

static EFI_FILE_PROTOCOL root,file;
static EFI_FILE_INFO info;
static UINTN available;
static int missing,opened;
void FreePool(void *p){assert(p==&info);}
EFI_FILE_HANDLE LibOpenRoot(EFI_HANDLE dev){(void)dev;opened++;return &root;}
EFI_FILE_INFO *LibFileInfo(EFI_FILE_HANDLE f){assert(f==&file);return &info;}
static EFI_STATUS EFIAPI close_file(EFI_FILE_HANDLE f){
    assert(f&&opened);opened--;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI open_file(EFI_FILE_HANDLE dir,EFI_FILE_HANDLE *out,CHAR16 *path,UINT64 mode,UINT64 attrs){
    assert(dir==&root&&path&&mode==EFI_FILE_MODE_READ&&!attrs);
    if(missing)return EFI_NOT_FOUND;
    *out=&file;opened++;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI read_file(EFI_FILE_HANDLE f,UINTN *n,void *buf){
    assert(f==&file);
    if(*n>available)*n=available;
    memset(buf,1,*n);available-=*n;
    return EFI_SUCCESS;
}
int main(void){
    EFI_LOADED_IMAGE image={0};
    root.Open=open_file;root.Close=file.Close=close_file;file.Read=read_file;
    UINT8 buf[64];
    missing=1;
    assert(!read_exact(&image,L"key",buf,sizeof buf)&&!opened);
    missing=0;
    for(int delta=-1;delta<=1;delta++){
        available=sizeof buf;
        info.FileSize=sizeof buf+delta;
        assert(read_exact(&image,L"key",buf,sizeof buf)==!delta&&!opened);
        info.FileSize=sizeof buf;
        available=sizeof buf+delta;
        assert(read_exact(&image,L"key",buf,sizeof buf)==!delta&&!opened);
    }
    info.Attribute=EFI_FILE_DIRECTORY;
    available=sizeof buf;
    assert(!read_exact(&image,L"key",buf,sizeof buf)&&!opened);
    return 0;
}
