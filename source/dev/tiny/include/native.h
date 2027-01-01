// The host exchanges values through this private mailbox at each turn.
#ifndef NATIVE_NW1_H
#define NATIVE_NW1_H
enum { NW_OPEN, NW_TIMER, NW_ENTER, NW_SPACE, NW_UP, NW_DOWN, NW_LEFT, NW_RIGHT, NW_NETWORK };
typedef struct {
    unsigned magic, event, seconds, after_ms, level, maximum, state[8];
    char title[33], line[4][65];
} NativeWindow;
extern volatile unsigned char __nx_mail[];
#define NW_MAIL ((volatile NativeWindow *)__nx_mail)
#define native_state (NW_MAIL->state)

static inline unsigned native_event(void){return NW_MAIL->event;}
static inline unsigned native_seconds(void){return NW_MAIL->seconds;}
static inline void nw_copy(volatile char *dst,const char *text,unsigned limit){
    unsigned i=0;
    while(text&&i<limit&&text[i]){
        unsigned c=(unsigned char)text[i];
        dst[i++]=c>=32&&c<=126?c:' ';
    }
    dst[i]=0;
}
static inline void native_window(const char *title){
    nw_copy(NW_MAIL->title,title,32);
    NW_MAIL->magic=0x31574e;
}
static inline void native_line(unsigned row,const char *text){
    if(row<4)nw_copy(NW_MAIL->line[row],text,64);
}
static inline void native_after(unsigned ms){
    NW_MAIL->after_ms=ms>3600000?3600000:ms&&ms<50?50:ms;
}
static inline void native_bar(unsigned value,unsigned max){
    NW_MAIL->level=value>max?max:value;
    NW_MAIL->maximum=max;
}
#endif
