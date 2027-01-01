#ifndef NATIVE_SAVER_H
#define NATIVE_SAVER_H
// HID completions and desktop presentation run on the foreground owner.
// Even an 8 kHz mouse only sets a flag. The existing status tick accounts
// for elapsed time, with no extra timer or TSC reads per input report.
static struct {
    uint64_t deadline;
    unsigned minutes;
    unsigned char activity,blank,drawn;
} saver;
static void saver_redraw(void);
static inline int saver_input(void){
    saver.activity=1;
    if(!saver.blank)return 0;
    saver.blank=0;
    saver_redraw();
    return 1;
}
#endif
