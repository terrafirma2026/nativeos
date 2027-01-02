#pragma once
#include <stdint.h>
#define MODEL_USAGE "model load [mask] /path | run /path | frame rgb|bgr|601|709 w h /path | bench | listen fmt w h peer-ip | stop | media | result | save /path | cancel | close"
int lab_model(const char *args,uint8_t *out,unsigned cap,int remote_io);
enum { PARK,DONE,AGAIN };
typedef struct {
    uint64_t counters[17];
    unsigned state[4],kind,arg,op,started;
    unsigned io,allowed,provision,power,quit,status,len,files;
} Command;
void console_parse(Command *,const char *,unsigned);
void console_cancel(Command *);
int console_step(Command *,const uint8_t *,unsigned,uint8_t *);
int sftp_step(uint8_t *,unsigned,unsigned *,int);
