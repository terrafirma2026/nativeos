#include <driver.h>

int main(void) {
    driver_bind(ND_PCH, "PCH temperature");
    if (driver_event() != ND_ATTACH && driver_event() != ND_REQUEST) return 0;
    unsigned raw = driver_input();
    if (raw < 100 || raw > 400) {
        driver_status("Sensor unavailable");
        return 0;
    }
    unsigned degrees = (raw - 100) / 2;
    char text[] = "000.0 C";
    text[0] += degrees / 100;
    text[1] += degrees / 10 % 10;
    text[2] += degrees % 10;
    if (raw & 1) text[4] = '5';
    driver_status(text + (degrees < 10 ? 2 : degrees < 100 ? 1 : 0));
    return 0;
}
