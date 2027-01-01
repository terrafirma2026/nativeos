// Trusted app ABI 1.0. Only the two exported symbols below cross the link boundary.
// Freestanding x86-64 SysV, little endian, natural alignment, no red zone.
#ifndef NATIVE_DESIGN_APP_H
#define NATIVE_DESIGN_APP_H
#include <stdint.h>
#include <stddef.h>

typedef uint64_t NativeInstance;
enum { N_APP_MAJOR=1, N_APP_MINOR=0, N_TEXT_MAX=96 };
enum { N_TEXT=1, N_ALARM=2 };
enum { N_OPEN=1, N_TIMER=2, N_CLOSE=3 };
enum { N_OK=0, N_FINISH=1, N_INVALID=-1, N_STALE=-2, N_UNAVAILABLE=-3 };

// Immutable, pointer-free metadata. Validate before entering app code.
typedef struct {
    uint32_t bytes;
    uint16_t major, min_minor;
    uint64_t required;
    uint32_t state_bytes, reserved;
} NativeAppInfo;

typedef struct {
    uint32_t bytes, kind;
    uint64_t now;   // Core-0 tick at foreground delivery.
    uint64_t due;   // Original N_TIMER deadline. Tick zero is valid.
} NativeEvent;

typedef struct {
    uint32_t bytes;
    uint16_t major, minor;
    uint64_t granted;
    uint64_t ticks_per_second;
    // Host copies the complete label on success.
    int32_t (*set_text)(NativeInstance, const char *, uint32_t);
    // One replaceable one-shot per instance. Close cancels it.
    int32_t (*wake_at)(NativeInstance, uint64_t);
} NativeServices;

// State is zeroed at launch, aligned to 16 bytes and retained until teardown.
typedef int32_t NativeAppStep(const NativeServices *, NativeInstance,
                              void *state, const NativeEvent *);
extern const NativeAppInfo native_app_info;
extern NativeAppStep native_app_step;

_Static_assert((sizeof(void*)==4 || sizeof(void*)==8) && sizeof(NativeAppInfo)==24,"app info v1");
_Static_assert(sizeof(NativeEvent)==24 && offsetof(NativeEvent,due)==16,"event v1");
_Static_assert(sizeof(NativeServices)==24+2*sizeof(void*) && offsetof(NativeServices,wake_at)==24+sizeof(void*),"services v1");
#endif
