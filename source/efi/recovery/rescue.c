enum { recovery=1 };
#include "../windows.h"
EFI_STATUS efi_main(EFI_HANDLE image,EFI_SYSTEM_TABLE *sys){
    InitializeLib(image,sys);
    self=image; out=ST->ConOut;
    Print(L"OptiPlex recovery - starting Windows\r\n");
    windows();
    return EFI_SUCCESS;
}
