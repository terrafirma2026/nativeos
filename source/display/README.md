# Shared display pipeline

Limine draws the ISO and installed boot menus. The Dell lab launcher, Linux installer and NativeOS desktop share the C rendering pipeline. Each environment owns its canvas. The UEFI, Linux and native adapters supply a framebuffer and input events.

```text
UEFI chooser ───┐
                ├─ setup panel ──┐
Linux installer ┘                │
                                 ├─ canvas → changed layers → graphics backend
NativeOS desktop ────────────────┘
```

[chooser.h](chooser.h) handles the Dell lab launcher's keys and countdown. Limine starts Live from the ISO after five seconds and offers two seconds to choose Windows on eligible installations.

[panel.h](panel.h) provides the common header, rows and selection highlight. The [installer adapter](../native/media/partition/display.c) binds the Linux framebuffer and restores the text console if graphics are unavailable. The installed desktop takes over the firmware framebuffer directly after the UEFI handoff. Linux remains on the installation media.

## Drawing a live view

NativeOS reads framebuffer dimensions, pitch and pixel order from the Multiboot2 handoff. The boot menu fits its content to that surface without switching video modes. The desktop [enumerates outputs](../native/drivers/gpu/firmware.h) and reads EDID where available. A monitor's preferred timing can differ from the active mode.

At **100%** one desktop unit is one pixel. A 1920 x 1080 output has a 1920 x 1080 desktop. Choose **75%** in Settings > Display for the previous compact layout at 1080p. On small screens the controls scale down to fit a 1024 x 600 layout. This changes control sizes without changing the monitor signal.

Up to eight outputs share one coordinate system and UI scale. Each independent output keeps its own active resolution and aspect ratio. The taskbar and icons follow the primary display. Pointer input uses the inverse drawing transform. When a mode or layout changes, NativeOS reflows windows and remaps pending mouse events.

Installed systems [save display profiles](../native/ui/adapters/display_store.h) for matching monitor configurations. A confirmed resolution and refresh rate can be restored on a supported single active output after the driver validates them again. With multiple active outputs, NativeOS restores compatible layouts and scale using the modes already running.

The boot processor owns the renderer. Take a snapshot of changing values before drawing. Keep hardware I/O and time reads outside the rasterizer. Drawing a strip twice with the same state must produce the same pixels.

1. For UEFI, bind the firmware framebuffer with `screen_open` and reserve `canvas_bytes()` for `canvas_init`. Only desktop canvas memory must survive the exit from boot services.
2. Optionally bind a read-only wallpaper using `canvas_background`. Use tightly packed pixels in display byte order. NativeOS keeps one optional 1920 x 1080 image and centre-crops it to each output without stretching. The caller owns and validates the image. Call again when replacing the image, even at the same address. A null base gives a black background.
3. Call `begin_frame()` and describe the entire visible scene. It starts with an empty layer. The drawing primitives use a 1600 x 900 reference rectangle. The viewport maps it onto the target at the chosen scale. The cursor uses physical pixels.
4. Use `begin_layer()` for each independently changing group. Preserve group order and keep empty groups when hiding a control. Record the cursor last. Unchanged groups are compared as commands and do not cause pixel work.
5. Call `present_frame(0, raster_span)` and check the result. Use a nonzero first argument for a forced full repaint after external changes to the framebuffer. An overflow returns zero and preserves the last successful scene.

```c
begin_frame();
box(0, 0, 1600, 900, 0x09111c);
label(80, 100, 500, 32, 0xeff5fc, "System");
begin_layer();
label(80, 180, 600, 28, 0x56deb3, link_status);
int ok = present_frame(0, raster_span);
```

The compositor compares old and new strips in RAM without reading the framebuffer. A strip containing only unscaled wallpaper can use the original pixels directly. An opaque window covering the strip supplies its own background. Scaled wallpapers and monitor seams use the same two scratch rows.

Each scene tracks layers that start with a large solid fill in a 64-bit mask. The renderer checks old and new bounds independently. Changes entirely behind a solid window update the retained commands and their index without submitting pixel work. Moving the window exposes the latest content. Partial overlaps and translucent areas still use normal composition.

Scenes hold up to 64 layers and 6,144 operations by default, or 12,288 on the desktop. Each glyph uses one operation. The [plot limits](canvas.h) reserve five traces for four CPU charts and RAM. Each trace interpolates 61 readings into 361 positions.

The CPU renderer indexes runs of 32 commands by their two-dimensional bounds. At 1920 × 1080 the index rounds out to eight-pixel cells. It skips runs outside the strip and reuses the index on unchanged frames. The final run stays unindexed so a pointer move can update the last layer independently.

For pointer motion alone, the desktop replays the underlying scene once within the old and new pointer bounds. It overlays both cursor positions on that strip and writes only the differences. Hover changes, clicks and other desktop updates use normal scene recording. When page flipping is active, the desktop first checks that both pages have the same underlying scene. It commits the new cursor position after the final strip, including when an interrupt splits the update.

## Pixel operations

Applications describe rectangles and images through the same API at every resolution. Give `gpu_blit` the actual source width, height and pitch in pixels, and the desired destination rectangle. The engine clips spans, handles partial vectors and scales images. Source pixels require ordinary 32-bit alignment. There is no vector padding or screen-size requirement for the image.

At NativeOS startup the CPU enables its available vector state. The [renderer](dispatch.h) times fills, fixed-opacity blends, copies, full stores and changed-pixel stores separately on private RAM. It selects a function only if it beats the baseline. The sample uses 256-pixel strips. The AVX and AVX2 candidates share a 256-bit copy. The x86-64 baseline already includes SSE2 framebuffer writes, so only i686 needs to test them as an optional path. Actual framebuffer bandwidth can differ. Small operations retain the inline path. Only complete, aligned cache lines qualify for the optional wide store routines.

- On x86 the candidates include SSE2, AVX copies and fills, AVX2, FMA blending and AVX-512F. The [CPU code](../native/core/cpu/vector.h) checks instruction and register-state support before dispatch. i686 retains a scalar path.
- Pi 4 uses a separate [NEON translation unit](neon.c). Interrupt handlers and stack switching stay integer-only. The framebuffer DMA driver still handles eligible tiles first.
- Scaled images, per-pixel alpha and glyph sampling retain their existing routines. The firmware launcher and Linux installer use the baseline renderer.

## Memory at 1920 × 1080

| Desktop allocation | Single scanout page | With page flipping |
| --- | ---: | ---: |
| Canvas | 400 KiB | 400 KiB |
| Extra scene | 0 | 200 KiB |
| Total without wallpaper | 400 KiB | 600 KiB |
| Total with the 8,100 KiB wallpaper | 8,500 KiB | 8,700 KiB |

The 407,312-byte desktop canvas takes 100 pages of 4 KiB. It contains two command lists, plot samples, damage rectangles and 2,048 bytes of strip storage. When [page flipping](../native/drivers/gpu/driver.h) is available, a third 201,584-byte scene takes 50 more pages. The totals exclude application state, stacks, decoding, EFI code, hardware scanout buffers and temporary menu storage.

## Backend boundary

- `frame.h` defines the surface, color mapping and blending.
- `gop.h` validates the UEFI surface before use.
- `canvas.h` records and compares layers.
- `raster.h` samples glyphs, boxes, charts and the cursor.
- `strips.h` clips and merges coverage during composition.
- `span.h` owns writes and the completion fence. It uses aligned 64-byte stores for fully changed blocks and scalar writes for partial blocks.

[The backend](engine.h) gets the retained scene once before rasterization. It can decline a frame or consume work and return the remaining regions for the strip renderer. The driver must finish any writes to those regions before handing them back. Presentation is separate, so a display controller can flip or transfer a completed frame without implementing the drawing commands.

`gpu_fill`, `gpu_blend` and `gpu_blit` record physical rectangles in display byte order. A scene may refer to eight pitched images. Keep their pixels immutable through retirement of the last referring scene, including the other page when flipping. A different destination size requests nearest-neighbour sampling. The optional high byte carries straight alpha. Text uses the existing glyph commands.

## Verification

From the repository root run `bash source/native/check.sh` for host tests. Build the lab launcher with `bash source/efi/menu/build.sh` before running `bash source/native/check-storage.sh` for the instrumented VM. See the project guide for dependencies. Native opens on the desktop. The host fixture runs the same controls against simulated hardware and checks idle writes, restoration, overlapping windows, input, removable storage changes and command overflow. The VM exercises the post-handoff USB path and file preview. The [Secure Boot test](../native/media/check-boot.py) also compares screenshots of the installer before and after confirmation.

To render PNG previews with sample readings, install libpng development headers and run the following from source/native after building. Supply the release wallpaper or omit the two arguments for a black base.

```sh
mkdir -p build/desktop
gcc -O2 -Wall -Wextra -Werror -Wno-unused-function -I. -Ibuild -DPREVIEW tests/ui/desktop_test.c -lpng -o build/desktop/preview
build/desktop/preview --wallpaper ../../EFI/OptiPlexLab/Alpine.bgrx
```
