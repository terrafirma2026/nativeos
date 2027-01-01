#include <driver.h>

int main(void) {
    driver_bind(ND_SATA, "SATA ports");
    if (driver_event() != ND_ATTACH && driver_event() != ND_REQUEST) return 0;
    unsigned count = 0;
    for (unsigned mask = driver_input(); mask; mask &= mask - 1) ++count;
    char text[] = "00 implemented ports";
    text[0] += count / 10;
    text[1] += count % 10;
    if (count == 1) driver_status("1 implemented port");
    else driver_status(text + (count < 10));
    return 0;
}
