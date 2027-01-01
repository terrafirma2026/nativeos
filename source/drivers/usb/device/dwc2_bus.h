#pragma once
extern unsigned dwc2_controller;
typedef struct {unsigned vendor,product,role,speed,interval;} Dwc2Hid;
extern Dwc2Hid dwc2_hid;
