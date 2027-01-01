// Host services for separately compiled libraries. Memory is in 4 KiB pages.
#pragma once
#include <stdint.h>
void *native_pages(unsigned count);
void native_release(void *p);
uint64_t native_walltime(void);
