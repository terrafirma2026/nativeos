#pragma once
#include "platform/types.h"
#include "display/frame.h"
#include "drivers/pci/device.h"
#define BOARD_MODEL "Orange Pi 5 Plus"
#define BOARD_VENDOR "Xunlong"
#define BOARD_PROCESSOR "RK3588 Cortex-A55 / A76"
#define ARM_DEVICES 32
#define USB_WORKSPACE
#define BOARD_NETWORK
void board_net_start(void *(*allocate)(uint32_t,unsigned));
#ifndef ARM_VIRT_TEST
#define BOARD_DW_MMC
#endif
#define BOARD_NVME_WORKSPACE
#define BOARD_MALI
const char *board_csf_start(const uint8_t *data,unsigned size,int queue);
unsigned board_gpu_report(unsigned char *out,unsigned cap,int check);
#define BOARD_HDMI_INPUT
const char *board_hdmi(int action);
const char *board_grab(void *(*allocate)(uint32_t,unsigned));
uint8_t *board_frame(unsigned *width,unsigned *height,int consume);
const char *board_snapshot(int save);
const char *board_media(void);
#define BOARD_EHCI
#define BOARD_OHCI
#include "drivers/usb/host/usb2.h"
enum { USB_PORTS=3 };
#define BOARD_OUTPUTS 2
#define BOARD_SURFACES_CHANGED rga_start
#define BOARD_DISPLAY_ADAPTER 0x3588
#include "drivers/gpu/arm_display.h"
void board_video(Display *out,void *(*allocate)(uint32_t,unsigned));
extern Device hosts[USB_PORTS];
extern unsigned host_count,host_first;
int rga_target(const Display *);
int rga_open(unsigned *key);
void rga_close(void);
int rga_submit(uint32_t address,unsigned count);
int rga_result(void);
void rga_reset(void);
int rga_idle(void);
int board_usb_irq(unsigned index,volatile uint32_t *iman);
