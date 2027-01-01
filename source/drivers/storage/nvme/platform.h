#pragma once
typedef struct {uintptr_t mmio;uint32_t id,irq,slot;} ArmNvme;
extern ArmNvme board_nvme;
extern volatile uint64_t nv_irqs;
int board_nvme_start(void);
