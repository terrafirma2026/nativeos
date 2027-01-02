// Keep launch order stable for desktop shortcuts and the SSH command IDs.
enum { APP_FILES, APP_CONSOLE, APP_MONITOR, APP_SETTINGS, APP_NOTEPAD,
       DESKTOP_ICONS, APP_STORE=DESKTOP_ICONS, APP_ELAPSED, APP_ELAPSED2, APP_SANDBOX, APPS };
_Static_assert(APPS<32,"window visibility mask");
static int timer_window(int id){return id==APP_ELAPSED||id==APP_ELAPSED2;}
static int window_min_w(int id){return timer_window(id)?396:WIN_MIN_W;}
static int window_min_h(int id){return timer_window(id)?238:WIN_MIN_H;}
enum { SEC_SYSTEM,SEC_DISPLAY,SEC_NETWORK,SEC_STORAGE,SEC_CPU,SEC_USB,SEC_SOUND,SEC_WIFI,SEC_BLUETOOTH,SEC_MOUSE,SEC_DEVICES,SEC_ABOUT,SECTIONS };

enum { ACT_CLOSE=100, ACT_OPEN, ACT_CREATE, ACT_RENAME, ACT_DELETE, ACT_PATH, ACT_SHORTCUT,
       ACT_REFRESH, ACT_UP, ACT_BACK, ACT_FORWARD, ACT_CTRL=256 };

// Explicit destinations may share an app instance. Opening an app ID alone
// restores that window without resetting its page.
enum { GO_HOME=APPS, GO_COMPUTER, GO_DESKTOP_DIR, GO_DESKTOP, GO_SETTINGS };
enum { GO_ELAPSED=GO_SETTINGS+SECTIONS };
// Keep labels inline. Repeated per-row pointers each cost an EFI relocation.
typedef struct {char text[20],hint[14];uint16_t command;} MenuEntry;
typedef struct {MenuEntry row;uint8_t key;} Launcher;
static const Launcher launchers[]={
    {{"Files","",GO_HOME},HID_F2},{{"Console","",APP_CONSOLE},HID_F3},
    {{"Task Manager","",APP_MONITOR},HID_F4},{{"Settings","",APP_SETTINGS},HID_F5},
    {{"Notepad","",APP_NOTEPAD},HID_F7},{{"Computer","",GO_COMPUTER},HID_F8},
    {{"Elapsed","",GO_ELAPSED},0},{{"Store","",APP_STORE},0},{{"Show desktop","",GO_DESKTOP},HID_F12}
};
enum { LAUNCHERS=sizeof launchers/sizeof launchers[0] };
