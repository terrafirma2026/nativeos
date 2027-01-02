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
except the last. The receiver accepts only the configured frame size up to
16 MiB. It tolerates reordered chunks within one frame and discards unfinished
frames on a newer sequence. There is no retransmission. Two slots separate
assembly from consumption. Only complete frames reach the foreground.
