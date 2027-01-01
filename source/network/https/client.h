#pragma once
#include <stdint.h>
#include "../../packages/source.h"
// One public response, owned first by the boot downloader and then by
// Native. A completed transfer remains immutable until Store consumes it.
enum { HEADER_LIMIT=4096 };
// Until Content-Length is validated, raw holds headers. The payload then
// starts at byte zero, just as it does for the firmware downloader.
_Static_assert(HEADER_LIMIT<=(unsigned)STORE_LIMIT,"catalogue buffer must also fit HTTP headers");
typedef struct { unsigned size,length; uint8_t raw[STORE_LIMIT]; } WebBody;
extern WebBody web_response;
static inline int web_complete(const WebBody *b){
    return b->length>256&&b->length<=STORE_LIMIT&&b->size==b->length;
}
enum { TLS_SEND=1, TLS_RECV=2, TLS_AGAIN=3 };
int native_tls_begin(const uint8_t *entropy);
int native_tls_io(uint8_t **ptr,unsigned *size);
void native_tls_ack(int op,unsigned n);
void native_tls_clear(void);
