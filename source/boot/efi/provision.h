// The development profile loads only fixed-size assets into caller-owned memory.
static int read_exact(EFI_LOADED_IMAGE *loaded,CHAR16 *path,UINT8 *dst,UINTN bytes){
    EFI_FILE_HANDLE root=loaded?LibOpenRoot(loaded->DeviceHandle):NULL;
    if(!root)return 0;
    EFI_FILE_HANDLE file=NULL;
    EFI_STATUS s=root->Open(root,&file,path,EFI_FILE_MODE_READ,0);
    root->Close(root);
    if(EFI_ERROR(s))return 0;
    EFI_FILE_INFO *info=LibFileInfo(file);
    UINTN n=bytes,extra=1;
    UINT8 tail;
    int ok=info&&!(info->Attribute&EFI_FILE_DIRECTORY)&&info->FileSize==bytes&&
        !EFI_ERROR(file->Read(file,&n,dst))&&n==bytes&&
        !EFI_ERROR(file->Read(file,&extra,&tail))&&!extra;
    if(info)FreePool(info);
    return !EFI_ERROR(file->Close(file))&&ok;
}
