#pragma once
#include "platform/types.h"
#include "display/frame.h"
#include "drivers/pci/device.h"
#define BOARD_MODEL "Orange Pi 5 Plus"
#define BOARD_VENDOR "Xunlong"
#define BOARD_PROCESSOR "RK3588 Cortex-A55 / A76"
#define ARM_DEVICES 32
typedef struct {unsigned live;} BoardStorage;
static inline const char *board_media(void){return "RAM";}
enum { USB_PORTS=3 };
void board_video(Display *out,void *(*allocate)(uint32_t,unsigned));
extern Device hosts[USB_PORTS];
extern unsigned host_count,host_first;
int board_usb_irq(unsigned index,volatile uint32_t *iman);
