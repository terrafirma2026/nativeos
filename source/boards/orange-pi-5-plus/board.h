#pragma once
#include "platform/types.h"
#include "display/frame.h"
#include "drivers/pci/device.h"
#define BOARD_MODEL "Orange Pi 5 Plus"
#define BOARD_VENDOR "Xunlong"
#ifdef ARM_VIRT_TEST
#define BOARD_PROCESSOR "ARM64 virtual CPU"
#else
#define BOARD_PROCESSOR "RK3588 Cortex-A55 / A76"
#endif
#define ARM_DEVICES 40
#define USB_WORKSPACE
#define BOARD_NETWORK
void board_net_start(void *(*allocate)(uint32_t,unsigned));
#ifndef ARM_VIRT_TEST
#define BOARD_DW_MMC
#endif
#define BOARD_NVME_WORKSPACE
#define BOARD_MALI
enum { MALI_DRAWS=32 };
typedef struct {
    unsigned slot,x,y,w,h,ink;
    unsigned bg,offset,stride; // zero stride selects a solid rectangle
} MaliDraw;
unsigned arm_mali_font(const uint8_t **data);
int board_mali_active(void);
unsigned arm_mali_views(Display *views,unsigned key);
int board_mali_submit(const MaliDraw *draws,unsigned n);
const char *board_mali_stop(void);
extern unsigned mali_targets;
extern int mali_frames; // 0 inactive, 1 ready, 2 submitted, -1 unsafe
const char *board_csf_start(const uint8_t *data,unsigned size,int job);
unsigned board_gpu_report(unsigned char *out,unsigned cap,int check);
#define BOARD_I2S
#define BOARD_AUDIO_NAME "ES8388"
enum { BOARD_HDMI_I2S=0xfddf8000u, BOARD_HDMI_CODEC=0xfdee0000u, BOARD_HDMI_ROUTE=2 };
enum { BOARD_AUDIO_FRAMES=8192, BOARD_AUDIO_CONTROLLER=0xfe470000u, BOARD_AUDIO_CODEC=0x8388 };
int board_audio_ready(void);
unsigned board_audio_inputs(void);
unsigned board_audio_outputs(void);
enum { BOARD_TX_I2S=0xfddf0000u, BOARD_TX_CODEC=0xfde80000u };
int16_t *board_audio_buffer(unsigned input,unsigned route);
unsigned board_audio_peak(void);
int board_audio_start(void);
void board_audio_stop(void);
int board_audio_result(void);
#define BOARD_ACTIVITY rk_activity
void rk_activity(int on);
const char *board_headphones(void);
#define BOARD_SENSORS
unsigned board_sensor_report(unsigned char *out,unsigned cap);
#define BOARD_IR
const char *board_ir(int action);
#define BOARD_HDMI_INPUT
const char *board_hdmi(int action);
#include "drivers/gpu/capture.h"
const char *board_capture(const VideoSink *sink);
const char *board_capture_stop(int disconnect);
uint8_t *board_frame(unsigned *width,unsigned *height);
void board_release_frame(void);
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
int rk_plane(const Display *);
int rga_target(const Display *);
int rga_open(unsigned *key);
void rga_close(void);
int rga_submit(uint32_t address,unsigned count);
int rga_result(void);
void rga_reset(void);
int rga_idle(void);
int board_usb_irq(unsigned index,volatile uint32_t *iman);

void arm_mali_wake(void);
