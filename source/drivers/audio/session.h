#include "control.h"
#include "pcm.h"
// Command stacks share this gate with deferred stream cleanup. Never
// hold a USB slot while acquiring it. Topology changes do not wait here.
static IoMutex audio_control;
static IoTask audio_task;
static int audio_closing;
static void sound_restore(void);
static inline int audio_busy(void){
    return audio_task.run||audio_closing||io_locked(&audio_control);
}
