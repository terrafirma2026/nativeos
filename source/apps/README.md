# Write a local Native app

Press **F3** for the local Console and enter `app example`. The Break timer counts down from 60. Space pauses or resumes it, Enter resets it, F9 minimises it and Esc stops it.

To change the program, use `app edit`. This opens a fresh copy in Notepad and preserves any unsaved document. Change the two occurrences of `set r0 60` and the `bar r0 60` limit to 30. Press Ctrl+S and save as `/workspace/Documents/Break.napp`. Return to Console with F3 and run these commands separately.

```text
app run /workspace/Documents/Break.napp
app status
app stop
```

Each successful NAPP launch replaces the previous windowed program, cancels its alarm and starts with fresh registers. An unreadable or invalid replacement leaves the previous program running. You can edit the file while the app runs. Save and run again to load the changes. Files in a Live RAM workspace disappear on power off.

## Run a saved x86-64 program

In [Notepad](../dev/README.md), choose **Run → Build .nx64...** and save your program as `/workspace/Documents/Sum.nx64`. Saved x86-64 programs run at CPL0 as trusted kernel code; use only trusted local code in this experimental runtime.

* In **Files**, open **Documents** and double-click the x86-64 file. Check the path and click **Run**. The default is **Cancel**. With the keyboard, select the file and press Enter, Tab and Enter.
* In **Console**, enter `app run /workspace/Documents/Sum.nx64`. Spaces in the path are allowed. Leave off the quotation marks.

Both routes show output and a return value or error in Console. The [loader](../ui/apps/console/app.h) checks the open file, copies it into temporary memory, closes the handle and checks the [NX64 header and entry offset](x64/image.h) before execution. Refresh the folder if its contents changed during confirmation. A terminal program leaves the existing local window and its timer intact. A successful window launch replaces the local window. Both formats share one slot. Use `app status` to inspect that slot and `app stop` to close it.

For a windowed C example press **F3**, enter `app c`, then choose **Run → Run x86-64** in Notepad. Press Space to pause or resume, Enter to restart and Esc to close. Edit the duration in the sample and run it again without rebooting. See the [window API](../dev/README.md#a-window-in-c) and [execution model](x64/README.md).

## A second example

Copy [score.napp](examples/score.napp) into the machine's workspace as `/workspace/score.napp`, or type this short version in Notepad. Run `app run /workspace/score.napp`. Up adds one task, Down removes one and Enter clears the score.

```text
NAPP 1
title Task counter
line 1 Completed tasks
line 2 {0}
line 3 Up adds one    Down removes one    Enter resets
bar r0 10
on open
set r0 0
on up
add r0 1
on down
ifzero r0 1
sub r0 1
on enter
set r0 0
```

The full example also displays the time since launch. An `after` request delivers one timer event. To keep updating, issue another `after` inside `on timer`. Use `seconds` to measure elapsed time even when a delivery is late.

## NAPP 1 file format

Use a lower-case `.napp` or `.txt` extension under `/workspace/`. The local Console accepts up to 73 characters including `app run `. Use printable ASCII with LF or CRLF line endings. A tab counts as one space. Blank lines and lines beginning with `#` are ignored. Files are limited to 4096 bytes and 96 characters per line. Names and commands are case-sensitive.

The first meaningful line is `NAPP 1`. Put all display declarations before the first handler.

| Declaration | Meaning |
| --- | --- |
| `title Break timer` | Required window title, up to 32 characters. The host adds the Local app prefix. |
| `line 1 Text {0}` | Up to four lines numbered 1 through 4. Define at least one. Each line may use `{0}` through `{7}` for register values. Text is limited to 64 characters and clipped to the window. Line 2 emphasises the main value. |
| `bar r0 60` | Optional progress bar. The maximum is a positive integer. The display clamps values above it. |
| `on open` | Required startup handler. Each handler runs to the next `on` or end of file. |
| `on timer` | Required if any handler uses `after`. |
| `on enter`, `on space`, `on up`, `on down`, `on left`, `on right` | Optional input handlers for the focused window. Standard desktop shortcuts remain available. |

Every handler contains 1 to 32 instructions and may appear once. A program can have at most 96 instructions. Registers `r0` through `r7` hold unsigned 32-bit integers, initially zero. Numbers are decimal integers from 0 through 4294967295. Addition, subtraction and multiplication wrap modulo 2³².

| Instruction | Effect |
| --- | --- |
| `set r0 10`, `copy r1 r0` | Assign an immediate number or copy another register. |
| `add r0 1`, `sub r0 1`, `mul r0 2`, `mod r0 10` | Update a register with an immediate operand. The modulus must be positive. |
| `seconds r0` | Store whole seconds since this program opened. |
| `ifzero r0 2` | Skip the next two instructions when r0 is zero. A skip must be positive and remain within this handler. |
| `after 1000` | Request or replace one alarm after 50 to 3600000 milliseconds. |
| `cancel` | Cancel the outstanding alarm. The last timer instruction in a handler wins. |
| `stop` | Close the local program and discard its state and pending events. |

## Trust boundary and checks

The [interpreter](napp.h) accepts text only. There is no instruction to read a host address, access another app, open files, use a device, contact a network or execute native code. The host reads the file chosen in Console, checks the open handle and length, copies the data and closes the handle before parsing it. A handler receives only its eight registers, a named event and its own elapsed time. Forward skips and the per-handler limit bound each turn. One one-shot alarm and an eight-key FIFO bound waiting work. Extra key events are dropped and counted by `app status`.

This is an interpreter boundary in one shared system image. It does not provide separate CPU address spaces or protect against bugs in Native itself. Elapsed's independently built ELF objects still require the host's exact [pins](pins.h). No ELF file can be launched with `app run`. The separate [Notepad C subset](../dev/README.md) uses F5 for short C programs.

From `source` on x86-64 Linux or WSL, `bash check.sh` includes [sandbox_test.c](../tests/ui/sandbox_test.c). The disposable QEMU test in `bash check-storage.sh` uses the local Console to load a workspace program, handle a timer and key, reject a broken replacement, switch to a valid replacement and stop it while Elapsed stays open.
