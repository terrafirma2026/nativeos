# Single-class variable boxes

This example trains from random weights on a CUDA PC. NativeOS runs the
result with the existing C inference engine. The output is a single
[format 1 grid](../../README.md#nim1-file-layout) with one selected peak.
No model, pictures or training checkpoints are included.

Use a separate empty working directory with at least 8 GiB of free disk.
Install PyTorch with CUDA, NumPy and OpenCV there. PyAV with libx264 is
optional for compression augmentation. Set the paths below to this folder
and a dataset with square images and single-class YOLO annotations.

```sh
python "$tools/prepare.py" "$dataset"
python "$tools/compress.py"  # optional, uses only training samples
python "$tools/train.py"
python "$tools/evaluate.py"
```

The dataset's `train_selected.txt` and `val_selected.txt` list relative paths
under `images/train` and `images/val`. Use matching text files under
`labels/train` and `labels/val` with up to 12 rows per image. Each row is
`0 cx cy width height` in normalised coordinates. Empty files count as
background. Keep generated labels out of validation. The cache excludes
training names shared with validation before the `.rf.` suffix. Independently
split by recording session where possible to avoid near-duplicate frames.

The trainer uses full-range BT.709 luma, 4 × 4 average pooling and six
convolutions. Each cell covers a 108 × 108 window with stride 16. At
640 × 640 the network emits a 34 × 34 × 5 grid (5,780 bytes). It folds batch normalisation before 12 quantisation-aware
epochs. Clamping weights to ±64 guarantees the adjacent pairs fit the AVX2
signed 16-bit intermediate. The exporter writes `boxes.nim`. Evaluation reads
the exported records and reports one top box per full 640 × 640 image.
A hit requires IoU ≥ 0.5 with any reference box. Positive-frame recall counts
images with a hit, so it cannot tell you how many individual objects were missed.
A score is a quantised logit, not a probability.

Copy the model and a 640 × 640 limited-range NV12 frame to NativeOS.
Run each command after its predecessor completes.

```text
model load 14 /workspace/boxes.nim
model frame 709 640 640 /workspace/frame.nv
model result
model bench
model result
model close
```

Use mask 0 for foreground execution. With the HD 530 decoder the image
engine reads Y directly and maps its range without building an RGB image.
The output box uses model coordinates. Apply a score threshold in the
application before accepting a detection.
