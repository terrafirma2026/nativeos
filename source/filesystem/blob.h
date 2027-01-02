#pragma once
#include <stdint.h>
// The caller selects its existing filesystem client. Read an exact buffer
// or pass *data=NULL for a page allocation up to limit. Return bytes read.
unsigned ws_read_blob(int remote_io,const char *path,uint8_t **data,unsigned limit);
// Create exclusively. Returns 0 on success, 1 on open failure, 2 on I/O failure.
int ws_create_blob(int remote_io,const char *path,uint8_t *data,unsigned bytes);
