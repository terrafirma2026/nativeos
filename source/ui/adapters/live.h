// The single-core ports share one interrupt counter for drawing and idle.
extern volatile unsigned foreground_irqs;
static inline int foreground_due(void);
#define DISPLAY_WAKE() foreground_irqs
#define DISPLAY_DUE() foreground_due()
#include "ui/panel.h"
