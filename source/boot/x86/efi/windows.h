// Shared by the Dell menu and recovery image. Recovery reports discovery progress.
#include <efi.h>
#include <efilib.h>
#include <efigpt.h>
static EFI_HANDLE self;
static EFI_SIMPLE_TEXT_OUT_PROTOCOL *out;
static void color(UINTN c) { out->SetAttribute(out,c); }
static void heading(CHAR16 *title) {
    color(EFI_LIGHTGRAY);
    out->ClearScreen(out);
    color(EFI_LIGHTCYAN);
    Print(recovery?L"\r\n  DELL  /  3050                                    OPTIPLEX LAB\r\n":L"\r\n  ///  NATIVE\r\n");
    color(EFI_DARKGRAY);
    Print(L"  ------------------------------------------------------------\r\n");
    color(EFI_WHITE);
    Print(L"\r\n  %s\r\n\r\n",title);
    color(EFI_LIGHTGRAY);
}
static UINT16 key(void) {
    EFI_INPUT_KEY k;
    UINTN n;
    for (;;) {
        BS->WaitForEvent(1,&ST->ConIn->WaitForKey,&n);
        if (ST->ConIn->ReadKeyStroke(ST->ConIn,&k)==EFI_SUCCESS)
            return k.ScanCode==SCAN_ESC ? 27 : k.UnicodeChar;
    }
}
static void back(void) {
    color(EFI_LIGHTCYAN);
    Print(L"\r\n  Press any key to return to firmware.\r\n");
    key();
}
static UINTN handles(EFI_GUID *g,EFI_HANDLE **list) {
    UINTN n=0;
    *list=NULL;
    if (EFI_ERROR(BS->LocateHandleBuffer(ByProtocol,g,NULL,&n,list))) return 0;
    return n;
}
static void windows(void) {
    if(recovery)heading(L"Windows Boot Manager");
    CHAR16 *path=L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi";
    EFI_HANDLE *all=NULL,match=NULL,child=NULL;
    // A one-time USB boot may skip connecting internal storage during POST.
    UINTN n=handles(&PciIoProtocol,&all);
    for (UINTN i=0;i<n;i++) {
        EFI_PCI_IO_PROTOCOL *io;
        UINT8 cls;
        if (!EFI_ERROR(BS->HandleProtocol(all[i],&PciIoProtocol,(VOID**)&io)) &&
            !EFI_ERROR(io->Pci.Read(io,EfiPciIoWidthUint8,11,1,&cls)) && cls==1)
            BS->ConnectController(all[i],NULL,NULL,TRUE);
    }
    if (all) FreePool(all);
    n=handles(&FileSystemProtocol,&all);
    if(recovery)Print(L"  Filesystems found           %d\r\n",n);
    UINTN count=0;
    for (UINTN i=0;i<n;i++) {
        EFI_BLOCK_IO *io=NULL;
        if (EFI_ERROR(BS->HandleProtocol(all[i],&BlockIoProtocol,(VOID**)&io)) ||
            !io->Media || io->Media->RemovableMedia || !io->Media->LogicalPartition) continue;
        EFI_GUID esp=EFI_PART_TYPE_EFI_SYSTEM_PART_GUID;
        VOID *tag=NULL;
        if (EFI_ERROR(BS->HandleProtocol(all[i],&esp,&tag))) {
            // UEFI partition info protocol, fixed header with System at byte 8.
            EFI_GUID part={0x8cf2f62c,0xbc9b,0x4821,{0x80,0x8d,0xec,0x9e,0xc4,0x21,0xa1,0xa0}};
            UINT8 *info=NULL;
            if (EFI_ERROR(BS->HandleProtocol(all[i],&part,(VOID**)&info)) || !info || info[8]!=1) continue;
        }
        EFI_FILE_HANDLE root=LibOpenRoot(all[i]),f=NULL;
        if (!root) continue;
        if (!EFI_ERROR(root->Open(root,&f,path,EFI_FILE_MODE_READ,0))) {
            f->Close(f);
            match=all[i];
            count++;
        }
        root->Close(root);
    }
    if (all) FreePool(all);
    if (count!=1) goto missing;
    EFI_DEVICE_PATH *dp=FileDevicePath(match,path);
    if (!dp) goto missing;
    EFI_STATUS st=BS->LoadImage(FALSE,self,dp,NULL,0,&child);
    FreePool(dp);
    if (!EFI_ERROR(st)) {
        color(EFI_LIGHTGRAY);
        out->ClearScreen(out);
        st=BS->StartImage(child,NULL,NULL);
    } else if (child) BS->UnloadImage(child);
    if(!recovery)heading(L"Windows Boot Manager");
    Print(L"  Windows loader returned (%r).\r\n",st);
    goto advice;
missing:
    if(!recovery)heading(L"Windows Boot Manager");
    Print(L"  No unique Windows loader found on a fixed EFI partition.\r\n");
advice:
    Print(L"  Use F12 > Windows NVMe or Windows Boot Manager.\r\n");
    back();
}
