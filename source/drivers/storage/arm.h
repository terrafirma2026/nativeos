#pragma once
// The boot argument selects a transport and, for tagged media, one disk.
enum {CARD_SD=1,ARM_USB=2,ARM_NVME=3,CARD_EMMC=4,CARD_SDHC=5};
typedef struct {unsigned workspace;const char *disk_id;} BoardStorage;
