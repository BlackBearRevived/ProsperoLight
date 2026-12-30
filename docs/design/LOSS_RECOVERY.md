# Loss recovery for H.264 and HEVC

Issue: [#246](https://github.com/BlackBearRevived/ProsperoLight/issues/246).
**Status: build options only, all off. Nothing here has run on a console yet.**

When a frame is lost, a release build asks the PC for a full keyframe. Two other
methods can be built in, for each codec separately.

| Build variable | Default | Meaning |
| --- | --- | --- |
| `LOSS_RECOVERY_H264` | 0 | `0` keyframe, `1` reference-frame invalidation, `2` intra refresh. |
| `LOSS_RECOVERY_HEVC` | 0 | The same, for HEVC (8-bit and 10-bit). |
| `REFERENCE_FRAME_INVALIDATION` | 0 | `1` sets both to `1`. |
| `LOSS_TEST_FRAMES` | 0 | Developer only. Loses one received frame in every N (at least 30); with PyroWave, only the end of it. |

PyroWave has no reference frames and is not affected. For its own handling of lost
packets see [PYROWAVE.md](../PYROWAVE.md#frames-with-lost-packets).

## Reference-frame invalidation

ProsperoLight tells the PC which frames were lost and skips what arrives until the
PC marks a frame that no longer uses them. That frame is an ordinary small one.

- The PC may use several reference frames, not one. The decoder's picture buffer is
  sized from the stream's own parameters, so it grows only when the PC uses more.
- The PC must support it. Sunshine offers it when its encoder does; otherwise the
  stream recovers with keyframes as before.
- A keyframe is requested when no usable frame came within 300 ms of the loss, or when
  VideoDec2 refuses a frame.
- VideoDec2 could also accept the frame and show a damaged picture without an error.
  Nothing in the app can detect that: it has to be looked for on the TV.

## Intra refresh

The PC re-encodes a strip of every frame without references. ProsperoLight goes on
decoding after a loss, and the damage disappears as the strips pass.

- Sunshine, Apollo, Vibeshine and Vibepollo use a fixed period of 300 frames. Damage can
  stay visible for up to 5 seconds at 60 FPS and 2.5 seconds at 120 FPS.
- Only NVENC does it, and the PC does not say whether it is active. With another encoder
  the damage stays until the next keyframe.
- A keyframe is still requested when VideoDec2 refuses a frame.

For these reasons it cannot become a default with today's hosts. It is here to be
compared.

## Comparing the methods

`LOSS_TEST_FRAMES` discards every second packet of one frame in every N as it arrives,
which is more than error correction repairs. The loss is the same for every method and
needs no change to the network. Build one package for each row and play the same scene
for two minutes or more, with diagnostic logs on:

```sh
make ffpfsc PERFORMANCE_DETAIL=1 LOSS_TEST_FRAMES=300                                         # keyframe
make ffpfsc PERFORMANCE_DETAIL=1 LOSS_TEST_FRAMES=300 REFERENCE_FRAME_INVALIDATION=1          # invalidation
make ffpfsc PERFORMANCE_DETAIL=1 LOSS_TEST_FRAMES=300 LOSS_RECOVERY_H264=2 LOSS_RECOVERY_HEVC=2 # intra refresh
```

Use the release build's other variables too, the same for each build. For latency
without loss, compare a build with and one without `REFERENCE_FRAME_INVALIDATION=1`,
both without `LOSS_TEST_FRAMES`.

`loss_recovery` in the performance summary holds the result:

| Field | Meaning |
| --- | --- |
| `method`, `test_frames` | What the build uses for the stream's codec. |
| `keyframe`, `without_keyframe` | The losses, by the kind of frame that ended them. |
| `count`, `frames_lost` | Losses, and frames missing in them. |
| `gap_mean_us`, `gap_p99_us`, `gap_max_us` | Time between the decoded pictures before and after a loss. |
| `refused_after_loss` | Times VideoDec2 refused a frame at, or up to 60 frames after, a recovery without a keyframe. |

With invalidation working, `without_keyframe.count` is close to the number of losses
and `refused_after_loss` is 0. If only `keyframe` counts, the PC did not offer
invalidation. Losses of the stream's own keyframes always need another keyframe.

A codec can switch to `1` by default once H.264 or HEVC, whichever it is, shows no
damage at 1080p and 4K, `refused_after_loss` stays 0, `gap_max_us` is lower than with
keyframes, and latency without loss is unchanged.

| Codec | Method | Mean gap | Largest gap | Damage seen | Latency without loss |
| --- | --- | --- | --- | --- | --- |
| H.264 | keyframe | not measured | not measured | not measured | not measured |
| H.264 | invalidation | not measured | not measured | not measured | not measured |
| HEVC | keyframe | not measured | not measured | not measured | not measured |
| HEVC | invalidation | not measured | not measured | not measured | not measured |
