#include <driver.h>

int main(void) {
    unsigned event = driver_event();
    driver_bind(ND_EDU, "EDU BAR");
    driver_match(0x1234, 0x11e8);
    if (event == ND_IDENTIFY || event == ND_DETACH) return 0;

    const volatile NativePciInfo *info = driver_pci_info();
    if (!info->bar_lo || !info->bar_len) {
        driver_status("EDU unavailable");
        return 0;
    }
    unsigned long long addr = ((unsigned long long)info->bar_hi << 32) | info->bar_lo;
    if ((unsigned long)addr != addr) {
        driver_status("EDU BAR out of range");
        return 0;
    }
    volatile unsigned char *bar = (volatile unsigned char *)(unsigned long)addr;
    if (*(volatile unsigned *)bar != 0x010000ed) {
        driver_status("EDU missing");
        return 0;
    }
    if (event == ND_ATTACH) driver_state[0] = 0x4e440000;
    unsigned value = ++driver_state[0];
    // The driver owns BAR0: exercise EDU's virtual-card register directly.
    *(volatile unsigned *)(bar + 0x04) = ~value;
    if (*(volatile unsigned *)(bar + 0x04) != value) {
        driver_status("BAR mismatch");
        return 1;
    }
    driver_status("BAR verified");
    return 0;
}
