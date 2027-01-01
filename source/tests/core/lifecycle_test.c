#include <assert.h>
#include <stdio.h>
#include <stdint.h>
static uint64_t fake_clock;
#define LIFE_NOW() fake_clock
#include "core/lifecycle.h"

int main(void){
    Activity ui,app;
    life_start(&ui);life_start(&app);
    assert(ui.pid&&app.pid&&ui.pid!=app.pid);
    {
        LIFE_SCOPE(&ui);
        fake_clock+=3;
        LifeScope parent=life_enter(&app);
        fake_clock+=8;
        LifeScope suspended=life_switch((LifeScope){0});
        fake_clock+=100;
        life_leave(&suspended);
        fake_clock+=2;
        life_leave(&parent);
        fake_clock+=7;
    }
    assert(!life_current.owner&&ui.ticks==10&&app.ticks==10);
    life_sample(&app,100);
    assert(app.percent100==1000);
    life_sample(&app,100);
    assert(!app.percent100);
    unsigned old=app.pid;
    {
        LIFE_SCOPE(&app);
        fake_clock+=8;
        life_start(&app);
    }
    assert(!app.calls&&!app.ticks&&app.pid!=old);
    life_serial=~0u;life_start(&app);assert(app.pid);
    puts("PASS nested handlers, parked time, sampling and slot reuse");
}
