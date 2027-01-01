// Standalone EFI development profile.
#include "inventory.h"
#include "pci.h"
#include "path.h"
#include "provision.h"
#include "processors.h"
#include "../clock_calibration.h"

static void speed_prepare(void){
    EFI_GUID guid=EFI_MP_SERVICES_PROTOCOL_GUID;
    EFI_MP_SERVICES_PROTOCOL *mp=NULL;
    if(EFI_ERROR(BS->LocateProtocol(&guid,NULL,(VOID**)&mp)))mp=NULL;
    processors_read(&cpu_topology,mp,cpu_leaf(1,0).b>>24);
    // A fragmented low-memory map need not prevent other APs starting.
    for(unsigned i=0;i+1<cpu_topology.count;i++){
        EFI_PHYSICAL_ADDRESS pool=0x9ffff;
        if(EFI_ERROR(BS->AllocatePages(AllocateMaxAddress,EfiLoaderCode,1,&pool))||pool<4096)return;
        if(!worker_page((UINT32)pool))return;
    }
}
// Keep one immutable source across resolution and topology changes.
static unsigned desktop_wallpaper(EFI_LOADED_IMAGE *loaded){
    EFI_TIME t={0};
    if(RT&&RT->GetTime&&!EFI_ERROR(RT->GetTime(&t,NULL)))wall_seed(t,ticks());
    enum { W=1920,H=1080,BYTES=W*H*4,PAGES=(BYTES+4095)/4096 };
    EFI_PHYSICAL_ADDRESS mem=0;
    if(EFI_ERROR(BS->AllocatePages(AllocateAnyPages,EfiLoaderData,PAGES,&mem)))return 0;
    UINT32 *pixels=(void *)(UINTN)mem;
    if(!read_exact(loaded,PLATFORM_WALLPAPER,(UINT8*)pixels,BYTES)){
        BS->FreePages(mem,PAGES);
        return 0;
    }
    if(screen.red_first)for(unsigned i=0;i<W*H;i++)pixels[i]=display_color(pixels[i]&0xffffff);
    outputs.wall_w=W;outputs.wall_h=H;
    canvas_background(pixels);
    return PAGES;
}
// Use the firmware inventory before ExitBootServices, without claiming a BAR.
static int quz_present(void){
    for(unsigned i=0;i<device_count;i++){
        Device *d=devices+i;
        if(d->assigned&&d->id==QUZ_PCI&&d->length[0]>=16384&&quz_identity(d,pci_read(d->key,8))&&
           !(pci_read(d->key,4)&5))return 1;
    }
    return 0;
}
// Standalone firmware entry for the Dell development build only.
EFI_STATUS efi_main(EFI_HANDLE image,EFI_SYSTEM_TABLE *sys){
    InitializeLib(image,sys);
    platform_prepare(sys);
    EFI_LOADED_IMAGE *loaded=NULL;
    if(EFI_ERROR(BS->HandleProtocol(image,&LoadedImageProtocol,(VOID**)&loaded)))loaded=NULL;
    if(!screen_open())return EFI_UNSUPPORTED;
    gpu_firmware();
    EFI_PHYSICAL_ADDRESS frames=0;
    if(EFI_ERROR(BS->AllocatePages(AllocateAnyPages,EfiLoaderData,
        (canvas_bytes()+4095)/4096,&frames)))return EFI_OUT_OF_RESOURCES;
    BootClock calibration={0};
    boot_clock_begin(&calibration);
    canvas_init((UINT32 *)(UINTN)frames);
    unsigned wall_pages=desktop_wallpaper(loaded);
    boot_clock_mark(&calibration,0);
    provisioned=read_exact(loaded,L"\\EFI\\OptiPlexLab\\Console.key",console_keys,sizeof console_keys)&&keys_present();
    if(loaded)storage_prepare(loaded);
    pci_snapshot();
    unsigned firmware_pages=0;
    if(quz_present()){
        UINT8 *image=AllocatePool(QUZ_BYTES);
        if(image){
            if(read_exact(loaded,L"\\EFI\\NativeOS\\iwlwifi-QuZ-a0-jf-b0-77.ucode",image,QUZ_BYTES)&&
               quz_valid(image,QUZ_BYTES)){
                quz_firmware=image;
                firmware_pages=(QUZ_BYTES+4095)/4096;
            }else FreePool(image);
        }
    }
    boot_clock_mark(&calibration,1);
    if(!hz)return EFI_DEVICE_ERROR;
    speed_prepare();
    EFI_PHYSICAL_ADDRESS base=0xffffffffULL;
    EFI_STATUS s=BS->AllocatePages(AllocateMaxAddress,EfiLoaderData,sizeof(Area)/4096,&base);
    if(EFI_ERROR(s))return s;
    ring=(Area *)(UINTN)base;
    zero((UINT8 *)ring,sizeof(Area));
    // Explicit Native allocations only. Do not charge firmware reservations
    // or hardware address holes as RAM consumed by Native.
    boot_pages=firmware_pages+wall_pages+(canvas_bytes()+4095)/4096+sizeof(Area)/4096+
               (loaded?(loaded->ImageSize+4095)/4096:0)+
               (nv.dma?sizeof(*nv.dma)/4096:0)+worker_count;
    EFI_MEMORY_DESCRIPTOR *map=NULL;
    UINTN bytes=0,k=0,ds=0;UINT32 ver=0;
    Print(L"Bare Metal " NATIVE_VERSION_W L" - handing off\r\n");
    if(BS->GetMemoryMap(&bytes,NULL,&k,&ds,&ver)!=EFI_BUFFER_TOO_SMALL)goto fail;
    UINTN cap=bytes+65536;
    if(EFI_ERROR(BS->AllocatePool(EfiLoaderData,cap,(VOID**)&map)))goto fail;
    for(int i=0;i<3;i++){
        bytes=cap;
        s=BS->GetMemoryMap(&bytes,map,&k,&ds,&ver);
        if(EFI_ERROR(s))break;
        s=BS->ExitBootServices(image,k);
        if(s==EFI_INVALID_PARAMETER)continue;
        if(EFI_ERROR(s))break;
        __asm__ volatile("cli":::"memory");
        native_start(map,bytes,ds);
    }
    stop("ExitBootServices failed. Power cycle.");
fail:
    BS->FreePages(base,sizeof(Area)/4096);
    return EFI_OUT_OF_RESOURCES;
}
