# Running C in Notepad

Open Notepad, type the example below and press **F5**, or choose **Run → Run C subset**. A dialog shows the return value and any output. Press Enter to return to the same document. F5 still opens Settings outside Notepad.

```c
#include <stdio.h>
int main(void) {
    puts("Hello from Native!");
    int total = 0;
    for (int i = 1; i <= 10; i++) {
        total += i;
    }
    return total;
}
```

The answer is 55. Change 10 to 20, run again and the answer becomes 210. An installed [Counter](examples/counter.c) sample opens in an unsaved copy. Save that copy under Documents to retain changes. Opening a sample leaves existing unsaved work alone.

## F5 language

The [F5 compiler](cc.h) accepts one `int main(void)` or `int main()` function. It emits private instructions for a [checked interpreter](vm.h). Programs use signed 32-bit integers. They have no native entry point, host calls, memory addresses or access to files, devices or the network.

| Construct | Accepted forms |
| --- | --- |
| Local variables | `int x = 0;` with an initializer. Block scope, no shadowing. |
| Arithmetic | Decimal literals, parentheses, unary `+`, `-`, `!`, binary `+`, `-`, `*`, `/` and `%` |
| Comparisons | `==`, `!=`, `<`, `<=`, `>`, `>=` |
| Statements | `=`, `+=`, `-=`, `*=`, postfix `i++` and `i--`, `return` |
| Control | `if` with optional `else`, `while` and three-part `for` with a declaration or assignment, condition and step. Bodies require braces. |
| Text | `//` and `/* */` comments. `puts("text")` prints a plain ASCII literal. Multiple calls share one line. The optional `#include <stdio.h>` is recognized without opening a file. |

The subset excludes other headers, macros, pointers, arrays, assembly, other functions, floating point and string escapes. The compiler accepts up to 2,048 bytes of ASCII source, 16 simultaneous locals, 16 levels of nesting and 256 instructions including an implicit zero return. The interpreter stops after 4,096 steps. Output holds 47 characters. Integer overflow, a zero divisor or a limit violation stops the run and reports an error. Native offers other work a turn every 64 tokens during compilation and every 128 instructions during execution.

## TinyCC in Notepad

The default build includes TinyCC. Set `NATIVE_TINYCC=0` when building to omit it. In Notepad, open **Run → Run with TinyCC**. Both compilation and execution happen locally in a bounded RV64 guest. F5 still selects the smaller language above.

```c
#include <stdio.h>
#define COUNT 4

int total(int *p, int count) {
    int sum = 0;
    for (int i = 0; i < count; i++) sum += p[i];
    return sum;
}

int main(void) {
    int values[] = { 3, 5, 8, 13 };
    puts("Sum of four integers");
    return total(values, COUNT);
}
```

This returns 29. Edit the array and select **Run with TinyCC** again to compile the updated text. The document may be unsaved. A fresh guest is created for each run. A fault or instruction limit returns control to Notepad with the document intact.

TinyCC supports functions, recursion, integer arithmetic, structs, macros, arrays and pointers into guest memory. The guest supplies only a virtual `stdio.h` and `puts`. The dialog shows the last line of output or the first diagnostic, up to 47 printable characters. Compiler warnings stop the run. Unsupported operations include general libc, floating point, inline assembly and file access. The included TinyCC RISC-V backend also has incomplete code generation for some valid C expressions. The compiler and program share an 8 KiB source limit, 4 MiB of temporary guest RAM and a budget of 16 million guest instructions. No object is saved, installed or executed by the host processor. See [the guest build notes and license](tiny/README.md).

## Build and run x86-64

Choose **Run → Run x86-64** to compile the current document and run it on the processor. Try the example with `total` above. The result should be 29, with the text “Sum of four integers”. The TinyCC compiler runs inside the same bounded RV64 interpreter used by the previous command. Its [x86-64 backend](tiny/nxlink.h) emits a freestanding executable. Native loads this output as trusted ring-0 kernel code in the shared address space. A fault or loop in the program can stop the machine, so use trusted code only.

To keep a build, choose **Run → Build .nx64...** and enter a new path such as `/workspace/Documents/Sum.nx64`. Building writes only the executable. The source keeps its name and unsaved state. Existing targets are refused. Use **Ctrl+S** to save your source separately. Files in a Live session last until shutdown.

Open Console with **F3** and enter the following command.

```text
app run /workspace/Documents/Sum.nx64
```

Use `int main(void)` and integer operations. The x86-64 profile supports functions, pointers, globals, arrays and structs. The virtual headers supply `puts` from `stdio.h`, fixed-width integer types from `stdint.h`, and `memcpy`, `memmove`, `memset` and `strlen` from `string.h`. The final `puts` line holds up to 47 printable characters. General libc, floating point, file access and direct device access are outside this profile. The signed Elapsed app and the local windowed app interpreter have separate interfaces.

The source limit is 8 KiB. The compiler has 4 MiB of temporary guest memory and at most 16 million interpreted instructions. Those instructions count compilation only. The x86-64 result runs at CPL0 as trusted kernel code with no execution limit. A saved file holds an eight-byte NX64 header and up to 64 KiB of image data. Use only trusted local code while the runtime is experimental.

## A window in C

Enter `app c` in Console to open [Ten ticks](examples/window.c) in Notepad. Build it as `/workspace/Documents/Ticks.nx64`, then launch it with `app run /workspace/Documents/Ticks.nx64` in Console. Press Space to pause or resume and Enter to restart. The progress bar advances once per timer event and stops at ten.

The x86-64 compiler supplies [`<native.h>`](tiny/include/native.h). Native calls `main(void)` once per event. Call `native_window` and return zero on every turn to keep the window open. Returning a nonzero value or omitting `native_window` closes it. The runtime does not preempt a window event, so a loop hangs the machine; return promptly so the desktop can present the updated window and deliver the next event.

| API | Behavior |
| --- | --- |
| `native_event()` | Returns `NW_OPEN`, `NW_TIMER`, `NW_ENTER`, `NW_SPACE`, `NW_UP`, `NW_DOWN`, `NW_LEFT` or `NW_RIGHT` (values 0 through 7 in order). |
| `native_seconds()` | Reads the host's seconds counter for this event. |
| `native_state[0]` through `native_state[7]` | Eight unsigned 32-bit values retained between calls. Store counters and flags here. |
| `native_window(title)` | Keeps the window open and sets its title, up to 32 printable ASCII characters. |
| `native_line(row, text)` | Sets one of four lines, numbered 0 through 3. Each holds up to 64 printable ASCII characters. |
| `native_bar(value, max)` | Sets the progress level, capped at the specified maximum. |
| `native_after(ms)` | Requests a one-shot timer. Nonzero delays are clamped to 50 through 3,600,000 milliseconds. Pass zero or omit the call to leave the timer disarmed. |

The title, lines and bar persist between calls. Each event starts with a fresh timer request and window flag. The top 512 bytes of the 64 KiB private data mapping are reserved for the window mailbox and `puts` output. The linker rejects global data that would overlap them.

## Host checks

From `source` on Linux or WSL, use the same source compiler and interpreter as Notepad.

```sh
mkdir -p build
cc -std=c11 -O2 -Wall -Wextra dev/run.c -o build/native-c
build/native-c dev/examples/counter.c
bash dev/check.sh
CC=clang bash dev/check.sh
```

Set `TCC` to a TinyCC executable to cross-check the fixed Counter sample on the host. The test links that sample's object with the host compiler. No external object enters the on-device interpreter. For the separate native application ABI, `bash apps/build.sh build` builds the pinned Elapsed fixtures.

Use `bash dev/tiny/check.sh` to check both TinyCC backends, the interpreter and Notepad export on the host with sanitizers. On x86-64 Linux this also runs fixed test inputs at the NX64 addresses. The [VM test](../tests/vm/nxcompile.h) checks Notepad compilation, ring-0 execution, export and saved-file reload on disposable hardware. `NATIVE_TINYCC=1 bash dev/check.sh` runs both compiler suites.
