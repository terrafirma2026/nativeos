#include <driver.h>

static void hex(char *out, unsigned value, unsigned digits) {
    while (digits) {
        out[--digits] = "0123456789ABCDEF"[value & 15];
        value >>= 4;
    }
}

int main(void) {
    driver_bind(ND_PCI, "PCI SMBus");
    // Match any SMBus controller, regardless of vendor or programming interface.
    driver_pci_class(0x0c0500, 0xffff00);
    if (driver_event() != ND_ATTACH && driver_event() != ND_REQUEST) return 0;
    char text[] = "SMBus 0000:0000 rev 00  I/O off";
    hex(text + 6, driver_pci_vendor(), 4);
    hex(text + 11, driver_pci_device(), 4);
    hex(text + 20, driver_pci_rev(), 2);
    if (driver_pci_info()->command & 1) {
        text[29] = 'n';
        text[30] = 0;
    }
    driver_status(text);
    return 0;
}
