#include <native.h>

int main(void) {
    unsigned event = native_event();
    if (event == NW_OPEN || event == NW_ENTER) {
        native_state[0] = native_state[1] = 0;
    } else if (event == NW_SPACE) {
        native_state[1] ^= 1;
    } else if (event == NW_TIMER && !native_state[1] && native_state[0] < 10) {
        ++native_state[0];
    }

    unsigned done = native_state[0], paused = native_state[1];
    native_window("Ten ticks");
    native_line(0, done == 10 ? "Finished" : paused ? "Paused" : "Running");
    native_line(1, "Space pauses or resumes. Enter restarts.");
    native_bar(done, 10);
    if (done < 10 && !paused) native_after(1000);
    return 0;
}
