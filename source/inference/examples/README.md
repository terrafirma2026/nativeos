# Single-scale face-window example

Run the offline trainer with NumPy and [scikit-image's LFW subset](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.lfw_subset).
Use the [25 × 25 data file](https://raw.githubusercontent.com/scikit-image/scikit-image/v0.25.2/skimage/data/lfw_subset.npy) locally.
The dataset stays on the development PC. Only the 576-byte NIM1 model and test inputs go to NativeOS.

```sh
python train.py lfw_subset.npy face.nim
```

The trainer holds out every fifth crop, trains on the remaining 160 plus their
horizontal reflections and quantises the learned weights. It averages 5 × 5 cells,
applies 16 learned 5 × 5 filters to those cells, then projects each response
to a single score. With a 640 × 640 input the output is a 124 × 124 grid. A
score of 128 is the decision boundary. Scores are clipped logits with 16
units per logit and a zero point of 128. They are not calibrated probabilities.

The quantised classifier accepted 20 of 20 held-out positives and 2 of 20
held-out negatives. These are crop results only. This tiny example has one
scale, no tracking and no estimate of false detections in ordinary scenes.

Upload the model and a tightly packed, limited-range BT.709 NV12 frame.
On a four-core x86-64 machine, use the following console commands. Use mask
0 for portable foreground execution. Wait for each operation to complete
before starting the next.

```text
model load 14 /workspace/face.nim
model frame 709 640 640 /workspace/frame.nv12
model result
model save /workspace/grid.u8
model bench
model result
model close
```

`frame` also accepts `601`, `rgb` and `bgr`. Width and height describe the
file. The prepared image stage resizes to the model dimensions. The peak
box is in model pixels. A peak is returned even below the threshold.
`bench` replays the resident frame 101 times. Total ticks include image
mapping, inference, completion events and peak search. Divide by the
reported tick frequency and frame count to obtain mean seconds per frame.
Disk reads, Ethernet and decoding are excluded.

## Live input over a private wired link

With the model loaded, run `model listen 709 640 640 192.168.1.164` using the
sender's IPv4 address. On that computer run
`python send.py 192.168.1.223 frame.nv12 --count 3600` using the receiver's
address. The sender loops the input at EOF. Use `model result` for counters and
`model stop` to unbind, then save the final grid or close the session.

This is an opt-in, unauthenticated test stream. Both UDP ports are 5600.
A lease loss stops the stream. Restart the listener for a new sequence.
Datagrams start with ASCII NVF1 and three big-endian 32-bit integers for
sequence, total bytes and zero-based chunk index. Chunks carry 1,400 bytes
except the last. Raw input must have the configured frame size up to
16 MiB. It tolerates reordered chunks within one frame and discards unfinished
frames on a newer sequence. There is no retransmission. Two slots separate
assembly from consumption. Only complete frames reach the foreground.

## Hardware H.264 round trip

The sender needs NumPy, PyAV with `h264_nvenc` and a compatible NVIDIA GPU.
Create the model and 48-frame moving test sequence on the sender. Copy just
`face.nim` to the receiver's workspace.

```sh
python train.py lfw_subset.npy face.nim --frames moving.nv
```

Run `model media` to see the registered decoder and compressed byte limit.
On the Dell run `model media open`, then check `model media`. State `VCS 2`
with a completed fence means ready. Opening is explicit and requires an idle
Skylake HD 530 (8086:1912) video ring, available interrupts and a free
1,325-page (5.18 MiB) graphics translation range. A failed open reports a reason.
Use `model media close` before retrying. A busy ring retains its DMA memory.

```text
model load 14 /workspace/face.nim
model listen avc 640 640 192.168.1.164
```

The sender runs uncapped by default. It encodes the next frame while the
Dell processes the previous one. Only one frame is outstanding on the wire.
On the PC one encoder worker runs independently of reply collection. File
encoding starts immediately. Live capture uses the last receiver and encode
times to aim for a packet ready 0.6 ms before the next send. This keeps the
image fresh without a fixed frame rate.
The frame count sets the run length. Use a new CSV path for each run.

```sh
python benchmark.py 192.168.1.223 moving.nv run.csv --count 28800
```

Use `--serial` to measure one complete frame at a time, or `--fps 60` to
reproduce the paced test. A codec time base of 60 Hz supplies timestamps
in uncapped mode and imposes no delay. The printed FPS counts matching
sequence replies over wall time. Check their contents separately below.

Each access unit is Annex B baseline H.264, with SPS, PPS and one progressive
CAVLC IDR slice and POC type 2. The coded dimensions are macroblock aligned.
The SPS may trim up to 14 lines of bottom padding in pairs. Thus a coded
1920 × 1088 picture can expose 1920 × 1080 visible pixels. Use limited-range
BT.709. Each encoded unit is limited to 1,020 KiB. Inter-frame video and
arbitrary camera streams are outside this example.

### Full desktop or 1080p file

With the decoder open and model loaded, replace the example IP with the
sender's address. Stop the listener before restarting sequence numbers.

```text
model stop
model listen avc 1920 1080 crop 420 0 1080 1080 192.168.1.164
```

```sh
python benchmark.py 192.168.1.223 --desktop live.csv --count 6000
```

This sends **all of Windows output 0** over unencrypted UDP. Use a private
link. The sender captures 1920 × 1080, converts to 8-bit NV12 and encodes
with NVENC. The CSV contains timing and detection results. The sender never
writes desktop pictures to disk. An unchanged desktop can repeat, so reply
throughput can exceed the display refresh rate.

The Dell writes each UDP payload into the decoder input buffer and checks
the H.264 headers as packets arrive. The [HD 530 slice command](https://github.com/intel/media-driver/blob/master/media_driver/agnostic/gen9/hw/vdbox/mhw_vdbox_mfx_g9_X.h#L1346-L1381)
takes a byte offset and length. This stream has one slice per picture, so
the Dell waits for all fragments before submitting it. A crop selects pixels
after decode. It cannot identify a range of compressed bytes to discard.

The image engine reads the tiled luma plane directly. It samples the central
1080 × 1080 square into the model's 640 × 640 input. Convert model coordinates
back to desktop pixels with `x = 420 + x_model × 1080 / 640` and
`y = y_model × 1080 / 640`. Use `crop 640 220 640 640` for a centre crop
without scaling. Omit the crop to resize the entire picture.

To use a reproducible 8-bit NV12 file, replace `--desktop` with
`input.nv --full-hd`. Pass `--full-hd --crop 420 0 1080 1080` to
`reference.py` for the first crop above.

### Finish and check a file run

After the sender finishes, stop reception and wait for the last job to finish.
Saving either file is optional. Use new paths.

```text
model stop
model result
model media save /workspace/last.nv
model save /workspace/last.u8
model close
model media close
```

Each 52-byte reply starts with `NVR1`, then six big-endian 32-bit fields
(sequence, x, y, width, height, score), a 64-bit ticks-per-second value and
four 32-bit tick intervals (decode, image mapping, inference through peak,
first chunk to peak). The sender waits for the matching sequence, with one
frame in flight. A timeout leaves just sequence and byte count in the CSV.
The [measurement notes](../ROADMAP.md) explain the clock boundaries.

To reproduce the correctness check, copy the final NV12 frame and score grid
back to the sender. Use the same encoder in uncapped mode or with `--fps 60`. The
checker re-encodes one sequence, decodes it in software, computes all scores
with NumPy and checks the CSV over complete repetitions.

```sh
python reference.py face.nim moving.nv run.csv --nv last.nv --grid last.u8
```
