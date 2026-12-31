#pragma once
#include "platform/types.h"
#include "platform/pci_device.h"
#include "../../../display/frame.h"
enum { PI_CPUS=4 };
typedef struct {
    Display display;
    uint64_t ram;
    unsigned cpu_mask,workspace;
    const char *usb_id;
} PiBoard;
typedef struct {
    const char *name,*driver;
    uintptr_t base;
    unsigned cls,irq,id;
} PiDevice;
typedef struct {unsigned vendor,product,role,speed,interval;} PiHid;
extern PiHid pi_hid;
extern PiDevice pi_device[24];
unsigned pi_temperature(void);
unsigned pi_address(void);
volatile uint32_t *pi_display_channel(void);
void pi_display_irq(void);
unsigned pi_display_batches(void);
void pi_activity(int);
unsigned pi_clock(unsigned);
int pi_header_start(void);
int pi_header_done(int);
extern volatile unsigned foreground_irqs;
extern unsigned pi_count,pi_controller;
void pi_desktop(const PiBoard *);
void pi_key(unsigned,unsigned);
void pi_keys(const unsigned char report[8]);
void pi_pointer(int,int,int,int);
void pi_network(unsigned phase,uint32_t ip,unsigned mbps);
void pi_log(const char *);
uintptr_t pi_sd_port(void);
void pi_sd_irq(uint32_t);
typedef struct {
    uintptr_t cfg,mmio;
    unsigned irq,index;
    Device endpoint;
} PiHost;
extern PiHost pi_host;
int pi_intx(int on);
void pi_xirq(void);
void pi_hid_changed(void);
uint64_t pi_io_deadline(uint64_t now);
enum { IO_BASE=60u<<20,IO_PAGES=1024,IO_END=IO_BASE+IO_PAGES*4096 };
static inline int pi_dma_window(const void *p,uint64_t bytes){
    uintptr_t a=(uintptr_t)p;
    return a>=IO_BASE&&a<IO_END&&bytes<=IO_END-a;
}
uint64_t pi_ms(void);
void pi_events(void);
int pi_transport(int working,int completed);
void pi_ssh_status(unsigned state);
uint64_t pi_wait(void);
// All ARM deadlines use the physical counter. Only uptime needs an epoch.
static inline uint64_t pi_ticks(void){
    uint64_t t;
    __asm__ volatile("isb; mrs %0,cntpct_el0":"=r"(t));
    return t;
}
extern uint64_t hz;
typedef struct {uint64_t samples,busy;unsigned job,value;} PiStats;
int pi_worker_stats(unsigned id,PiStats *s);
int pi_work(unsigned id,unsigned op);
const char *pi_power(int);
