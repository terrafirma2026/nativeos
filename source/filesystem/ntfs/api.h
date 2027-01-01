#pragma once
#include <stdint.h>
int nt_mount(unsigned,uint32_t,unsigned*);
int nt_unmount(unsigned);
int nt_open(unsigned,const char*,unsigned);
int nt_close(unsigned,int);
int nt_io(unsigned,int,uint64_t,uint8_t*,unsigned,unsigned,unsigned*);
int nt_stat(unsigned,const char*,unsigned*);
int nt_next(unsigned,char*,unsigned*);
typedef struct {uint64_t dir;int64_t pos;} NtCursor;
int nt_cursor(unsigned,NtCursor*,int);
int nt_change(unsigned,unsigned,const char*,const char*);
int nt_space(unsigned,uint64_t*,uint64_t*);
