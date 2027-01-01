#pragma once
// Boot scanouts remain stable across hotplug. Identification is independent
// of the route. An attached monitor can have no usable framebuffer.
#include "display/frame.h"
typedef struct {
    Display mode;
    unsigned sensed,present;
    char model[14];
    uint64_t sink;
} ArmConnector;
extern ArmConnector arm_ports[BOARD_OUTPUTS];
extern Display arm_extra;
extern unsigned arm_port_revision;
void board_detect(void);
