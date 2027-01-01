#include "acpi_tables.h"
static void acpi_scan(EFI_SYSTEM_TABLE *sys){
    boot_fadt=boot_iommu=boot_madt=NULL;
    boot_acpi=has_wdat=0;
    EFI_GUID acpi=ACPI_20_TABLE_GUID;
    for(UINTN i=0;i<sys->NumberOfTableEntries;i++){
        EFI_CONFIGURATION_TABLE *t=&sys->ConfigurationTable[i];
        if(!eq((UINT8*)&t->VendorGuid,(UINT8*)&acpi,16))continue;
        acpi_root(t->VendorTable);
    }
}
