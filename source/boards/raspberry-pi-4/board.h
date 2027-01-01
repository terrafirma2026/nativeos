#pragma once
#define BOARD_SD_WORKSPACE
#include "platform/types.h"
#include "drivers/pci/device.h"
#define ARM_DEVICES 24
#define BOARD_USB_INVENTORY
#define USB_WORKSPACE
#define BOARD_NETWORK
const char *board_media(void);
#define BOARD_MODEL "Raspberry Pi 4 Model B"
#define BOARD_VENDOR "Raspberry Pi"
#define BOARD_PROCESSOR "Arm Cortex-A72"
extern unsigned pi_controller;
typedef struct {unsigned vendor,product,role,speed,interval;} PiHid;
extern PiHid pi_hid;
unsigned pi_address(void);
volatile uint32_t *pi_display_channel(void);
void pi_display_irq(void);
unsigned pi_display_batches(void);
void pi_activity(int);
int pi_header_start(void);
int pi_header_done(int);
uintptr_t pi_sd_port(void);
void pi_sd_irq(uintptr_t base);
typedef struct {
    uintptr_t cfg,mmio;
    unsigned irq,index;
    Device endpoint;
} PiHost;
extern PiHost pi_host;
enum {USB_PORTS=1};
int board_usb_irq(unsigned index,volatile uint32_t *iman);
