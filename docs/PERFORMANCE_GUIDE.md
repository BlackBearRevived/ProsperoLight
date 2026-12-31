# Video quality and performance

[← Back to README](../README.md) · [User guide](USER_GUIDE.md) · [Frame pacing test matrix](PACING_TEST_MATRIX.md)

The streaming bitrate is only one part of picture quality. The PS5 must receive, decode and present each frame before its display deadline. Codec, resolution, FPS, encoder behavior, network stability and output mode all matter.

## Which codec should I use?

| Codec | Best starting point | Important limitations |
| --- | --- | --- |
| **HEVC (native)** | General-purpose streaming, especially 1440p/4K and HDR10 | At high resolution and FPS, VideoDec2 decoding can become the bottleneck even on a fast LAN. |
| **H.264 (native)** | Compatibility with conventional Sunshine hosts | 4K, particularly 90/120 FPS, can exceed the decoder's throughput budget. |
| **PyroWave (Vulkan)** | High-bitrate experimentation with a compatible Vibepollo/Vibeshine host | Requires explicitly advertised PyroWave profiles, disabled host compression and substantial reliable LAN bandwidth. |

PyroWave is an optional GPU codec, **not** an HEVC/H.264 quality preset. Its bitrate scale is different, and it is not available from an ordinary Sunshine host unless that host supports it. See [PyroWave](PYROWAVE.md) for supported formats, setup and protocol details.

## Native HEVC bitrate limits

> [!WARNING]
> **More bitrate does not necessarily mean better streaming.** In measured 4K HEVC sessions, too much compressed data caused decoder backlog, growing delay and periodic freezes. Use the performance overlay to distinguish this from packet loss.

![Measured native 4K HEVC bitrate behavior](images/bitrate-limits.svg)

| Native 4K HEVC source | Smooth in measured tests up to | Freezes observed above | Conservative recommendation |
| --- | --- | --- | --- |
| **120 FPS** | 80 Mbps | 100 Mbps | **80 Mbps or less** |
| **90 FPS** | 115 Mbps | 145 Mbps | **100 Mbps or less** |
| **60 FPS** | 115 Mbps | ~190 Mbps *(extrapolated)* | **100 Mbps or less**; 150 Mbps is unverified |

These are **observations from one PS5 test setup**, not universal hardware specifications. They were measured with HEVC SDR and eight slices per frame, decoding one frame at a time (Classic). Other encoders, GOP settings, firmware, HDR, decoder pipelines and frame-size distributions can behave differently. Lower resolutions are not independently characterized by the table.

The setting in ProsperoLight is the **requested bitrate ceiling**. Sunshine may deliver much less in an easy scene. The original measurements found that a nominal 80 Mbps configuration sometimes delivered only about 24 Mbps; an upper setting of 300 Mbps could produce about 160 Mbps. Diagnose from actual stream traffic and decode metrics, not the slider alone.

The original analysis modeled a 4K HEVC decode cost of approximately 3.7 ms plus 45 µs per KiB of compressed frame data in one measured regime (and another regime above approximately 105 KiB). At 120 FPS, the source period is about 8.33 ms. This explains why extremely large compressed frames can saturate decoding despite ample GPU/display or LAN bandwidth. See [Performance Round 4](PERFORMANCE_ROUND_4.md) for the source measurements and [the plotting script](../tools/plot-bitrate-limits.py).

For native **H.264 4K60**, the UI warns around 80 Mbps. Native **H.264 4K90/120** may be decode-limited even at lower bitrates: use HEVC or reduce resolution rather than assuming that frame pacing will solve throughput limits.

## Bitrate suggestions

When a stream ends, ProsperoLight looks at what it measured, one second at a time, and may suggest another bitrate for that PC and codec. Nothing changes until you choose **Use for this PC**. After a stream that used a game's own bitrate, the suggestion is for that game and the button is **Use for this game**.

To stop these questions, turn off **Settings → Stream quality → Bitrate suggestions**. It is on by default and applies to every PC and game. The message about [one slice per frame](#one-slice-per-frame) still appears, without a suggestion.

| What the stream showed | What you see |
| --- | --- |
| Frames lost in at least 10% of the seconds, or at least 1% of all frames lost over three or more seconds | **The network limited this stream.** A lower bitrate |
| Decoding slower than the frame rate allows in at least 10% of the seconds, without that much loss | **The PS5's decoder limited this stream.** A lower bitrate |
| Trouble in at most 2% of the seconds, and the busiest ten seconds used at least 90% of the setting | A higher bitrate, up to the limit below |
| Anything else, or a bitrate [changed during the stream](USER_GUIDE.md#change-the-bitrate-during-a-stream) | No suggestion |

- The first five seconds are left out, and at least 60 more are needed.
- If decoding was slow and the PC sent [one slice per frame](#one-slice-per-frame), the message says so. That needs only 10 seconds and also appears without a suggestion.
- [Automatic bitrate](USER_GUIDE.md#automatic-bitrate) looks for the same two kinds of trouble during the stream. If it changed the bitrate, there is no suggestion.
- About a fifth of the setting goes to packet overhead and error correction, so 80 Mbps of video counts as using a 100 Mbps setting.
- A stream that used less than 30% of its setting gets no lower suggestion: its bitrate was not the problem.
- A lower suggestion is three quarters of the setting, or of what the stream used if that is less.
- With a [PyroWave preset](#pyrowave-bitrate-and-latency) there is no higher suggestion. Accepting a lower one gives the PC a bitrate of its own, which then goes before the preset.
- A higher one is a quarter more, never above 80 Mbps for HEVC over 90 FPS, 110 Mbps for other HEVC, 80 Mbps for H.264 or 500 Mbps for PyroWave. H.264 at 4K above 60 FPS never gets one.

These thresholds are cautious first choices based on the limits on this page, not the result of a separate study. A stream started from a home screen shortcut that closes ProsperoLight afterwards shows no suggestion. With **Diagnostic logs** on, the session log has a `bitrate` line with the measurements and the reason, also when nothing is suggested; please include it if a suggestion looks wrong.

## One slice per frame

ProsperoLight asks the PC to split each H.264 or HEVC frame into eight slices, which the PS5 decodes in parallel. Some encoders ignore this and send one slice, such as Sunshine's Vulkan encoder on Linux ([#49](https://github.com/BlackBearRevived/ProsperoLight/issues/49)). A frame then takes about 6 ms plus 256 µs per KB to decode, so 4K60 keeps up only to roughly 20 Mbps of actual video.

The **Stream** row of the statistics shows the slices received and requested, for example `slices 1/8`. If it shows one:

- Lower the bitrate, or use a lower frame rate.
- Use another encoder on the PC. With an NVIDIA card on Linux, look for `Encoder [nvenc] failed` or a CUDA error in Sunshine's log: Sunshine falls back to Vulkan when NVENC does not start.

## When decoding falls behind

A burst of very large H.264 or HEVC frames can take longer to decode than the frame rate allows. Later frames then wait, and controls feel slow. When frames have waited more than 80 ms and the queue keeps growing for 100 ms, or does not clear within 250 ms, ProsperoLight discards the waiting frames and asks the PC for a keyframe. You may see one short hitch, and the delay is gone.

This happens at most three times until decoding has kept up for 30 seconds. After that a message says that the stream is too much for the PS5's video decoder: lower the bitrate, resolution or frame rate. **Automatic bitrate** lowers the bitrate by itself after the first time. PyroWave is not affected.

How it works, its build options and how to test it: [decoder overload](design/DECODER_OVERLOAD.md).

## PyroWave network guidance

PyroWave offers a higher bitrate control range (up to 1000 Mbps). To find what your network carries, use [**PCs → Test network**](USER_GUIDE.md#test-the-network-for-pyrowave) (Vibepollo 2.0.1 or newer). Use wired Ethernet. The PS5's port is gigabit, so that is the ceiling: at 4K120, a setting of 800 Mbps sends about 610 Mbps of video, because the host reserves part of the bitrate for packet overhead and error correction.

**Above about 600 Mbps, the PC's network adapter is usually what loses packets, not the PS5.** The host sends each frame as a burst. When the adapter's transmit queue is full for more than 2 ms, Vibepollo drops the rest of the frame, and the PS5 sees it as lost packets. Two Windows adapter settings made the difference in testing ([#143](https://github.com/BlackBearRevived/ProsperoLight/issues/143)):

| Adapter setting | Windows default | Recommended |
|---|---|---|
| Transmit Buffers | 512 | 2048 (or the largest offered) |
| Energy Efficient Ethernet | On | Off |

With an Intel I211 at 4K120 and 800 Mbps, the defaults lost 0.2% of packets and 155 frames in about three minutes; the recommended settings lost 0.008% and 9 frames, and a later run lost none. Both settings were changed together, so it isn't known which one matters more.

To change them on the PC, run PowerShell as administrator (the network connection drops for a few seconds):

```powershell
Set-NetAdapterAdvancedProperty -Name Ethernet -RegistryKeyword "*TransmitBuffers" -RegistryValue 2048
Set-NetAdapterAdvancedProperty -Name Ethernet -RegistryKeyword "EEELinkAdvertisement" -RegistryValue 0
```

Replace `Ethernet` with the adapter's name if it differs. Setting names vary by adapter and driver: `Get-NetAdapterAdvancedProperty -Name Ethernet` lists them, and the same settings appear in Device Manager under the adapter's **Advanced** tab (sometimes as *Green Ethernet* or *Power Saving Mode*).

These results are from one PC and one network, **not general quality or latency guarantees**. Raise the bitrate in steps and watch the overlay's **Loss 60s** and **Drops** rows. Avoid treating high bandwidth as useful when the source quality does not benefit.

### PyroWave bitrate and latency

**With PyroWave, a higher bitrate also means more latency.** A frame can only be decoded once all of it has arrived, and the PS5's network port carries 1 Gbps. At 4K120, a setting of 800 Mbps makes a frame about 690 KB, which needs about 5.5 ms on the wire. Decoding and rendering it takes about 0.55 ms. At 400 Mbps the same frame needs about 2.8 ms.

**Settings → Stream quality → Bitrate preset**, shown while PyroWave is the codec, makes that choice for you. Each preset shows the time one frame needs:

| Preset | Aim |
| --- | --- |
| **Low Latency** | Two thirds of Balanced, at most 400 Mbps |
| **Balanced** | A value for the resolution, frame rate, chroma and bit depth, at most 600 Mbps |
| **Best quality** | Twice Balanced, at most 800 Mbps for a wired gigabit connection |
| **Custom** | The bitrate you set yourself. This is the default, also after an update |

| Stream (4:2:0) | **Low Latency** | **Balanced** | **Best quality** |
| --- | --- | --- | --- |
| 1080p60 | 70 Mbps, 1.0 ms | 100 Mbps, 1.4 ms | 200 Mbps, 2.8 ms |
| 1080p60 10-bit | 80 Mbps, 1.1 ms | 120 Mbps, 1.7 ms | 240 Mbps, 3.3 ms |
| 1080p120 | 130 Mbps, 0.9 ms | 200 Mbps, 1.4 ms | 400 Mbps, 2.8 ms |
| 1080p120 10-bit | 160 Mbps, 1.1 ms | 240 Mbps, 1.7 ms | 480 Mbps, 3.3 ms |
| 1440p60 | 100 Mbps, 1.4 ms | 140 Mbps, 1.9 ms | 290 Mbps, 4.0 ms |
| 1440p60 10-bit | 120 Mbps, 1.7 ms | 170 Mbps, 2.4 ms | 350 Mbps, 4.8 ms |
| 1440p120 | 190 Mbps, 1.3 ms | 290 Mbps, 2.0 ms | 580 Mbps, 4.0 ms |
| 1440p120 10-bit | 230 Mbps, 1.6 ms | 350 Mbps, 2.4 ms | 690 Mbps, 4.8 ms |
| 4K60 | 170 Mbps, 2.4 ms | 250 Mbps, 3.5 ms | 500 Mbps, 6.9 ms |
| 4K60 10-bit | 200 Mbps, 2.8 ms | 300 Mbps, 4.2 ms | 600 Mbps, 8.3 ms |
| 4K120 | 330 Mbps, 2.3 ms | 500 Mbps, 3.5 ms | 800 Mbps, 5.5 ms |
| 4K120 10-bit | 400 Mbps, 2.8 ms | 600 Mbps, 4.2 ms | 800 Mbps, 5.5 ms |

"10-bit" is HDR or 10-bit SDR. 4:4:4 gets 40% more, up to the same limits.

- A preset follows the stream: change the resolution or frame rate, also for one game, and the bitrate changes with it.
- **Bitrate** then shows the preset's value and is locked. Your own value is kept and comes back with **Custom**.
- A bitrate set for a PC or a game goes before the preset.
- With [Automatic bitrate](USER_GUIDE.md#automatic-bitrate), the preset is the upper limit. A stream that started above 500 Mbps stays at 500 or less once it was lowered.
- Above 600 Mbps the PC's network adapter needs the settings from [PyroWave network guidance](#pyrowave-network-guidance).

The times are **calculated, not measured**: 83% of the setting as video packets, sent back to back at gigabit speed. A PC that spaces its packets out takes longer. The **Arrive** row of the detailed [statistics](#reading-the-statistics-overlay) shows the real time from a frame's first packet to its last. The bitrates are first choices too and have not been compared on a TV yet.

## HDR tone mapping

A PC renders HDR for the peak brightness of its own display. A virtual display often reports 1000 nits or more, so on a TV that reaches 600–800 nits the brightest details clip. **Settings → Picture calibration → HDR tone mapping** (off by default) fits the stream to the TV on the PS5, for HEVC and PyroWave:

- The TV's peak comes from the PS5's own HDR adjustment (**Settings → Screen and Video → Video Output → Adjust HDR** on the console). The panel beside the setting shows what was measured. The PS5 stores the peak in 32 steps, so it is approximate, and a console that was never adjusted reports 981 nits.
- **TV peak brightness** replaces that value with one between 400 and 4000 nits. Lower it if highlights still clip; raise it if they look dull.
- The PC's peak comes from the HDR information the host sends about its display. If it is not above the TV's peak, or the host sends none, the picture is left exactly as it is.
- Only highlights change, along the BT.2390 curve; the rest of the picture keeps its brightness. Very saturated highlights can lose a little saturation.

Sunshine, Apollo and Vibepollo do not read the TV's peak from the client, so ProsperoLight cannot make Windows use it. If you would rather have games render for your TV, give the PC's display the right peak, then leave tone mapping on or off: with matching peaks it does nothing.

- **Vibepollo:** create a profile with Microsoft's [Windows HDR Calibration](https://apps.microsoft.com/detail/9n7f2sm5d1lr) app while streaming to the TV, then select it as the HDR profile of the PS5's client in Vibepollo's web interface.
- **Games with their own HDR settings:** set the game's peak brightness to the value shown in ProsperoLight.

With logging on, the stream log has a line such as `HDR tone mapping: host_peak=1499 tv_peak=736 active=1`.

## Frame pacing modes

| Mode | Purpose | Behavior |
| --- | --- | --- |
| **Unpaced** | Minimum intentional client buffering | Present the newest ready picture without adding a source-cadence wait; V-Sync still affects output. |
| **Paced** | Regular timing on fixed-refresh output | Fit source cadence to 60 Hz for requested FPS ≤60 or high-refresh output above 60, including fractional placement such as 90 FPS on fixed 120 Hz. |
| **Paced+VRR** | Adaptive timing on variable-refresh output | Use the incoming source clock and a shared real-frame/repeat scheduler, adapting to changes in actual captured FPS. Falls back to fixed-output pacing when VRR is unavailable. |

**Low Latency / Balanced / Smooth** are timing profiles for active Paced+VRR output. Their *maximum* adaptive intentional reserve is **0 / 8 / 16 ms** respectively; this is not a fixed delay added to every frame. Actual physical panel scanout and input-to-photon latency are not measured by the application.

### Variable FPS and frame repetition

On a static desktop, the host may send fewer frames than the configured 60/90/120 FPS. In active VRR mode, ProsperoLight can repeat the last decoded image so the display receives a viable scanout cadence; it does **not** invent new animation frames. Fresh frames take priority over optional repeats, and the scheduler adapts when motion resumes.

The following are illustrative **steady-state scheduler targets** derived from the current source-code policy, not guaranteed TV readings:

| Incoming source rate | Possible repeat factor | Scheduler target |
| ---: | ---: | ---: |
| ~16 FPS (sparse capture) | 5× | ~80 Hz |
| 30 FPS | 3× | ~90 Hz |
| 35 FPS | 3× | ~105 Hz |
| 40 FPS | 2× | ~80 Hz |
| 50 FPS | 2× | ~100 Hz |
| 51 FPS | 2× | ~102 Hz |
| 60 FPS | 1× | ~60 Hz |
| 90 FPS | 1× | ~90 Hz |
| 120 FPS | 1× | Limited by the nominal ~119.88 Hz high-refresh mode |

Actual transitions involve hysteresis, source timestamp fitting, repeat admission rules and hardware behavior. A brief source-FPS dip does not immediately force a new factor. VRR API state alone does not prove physical HDMI refresh. The same TV may also show brightness fluctuations when its actual scanout interval varies.

Implementation and measurement details: [Configuration](CONFIGURATION.md#source-clock-frame-pacing), [frame-pacing measurements](frame-pacing-measurements.md) and the [repeatable test matrix](PACING_TEST_MATRIX.md).

### Waiting for the TV's refresh

A picture that is ready just after a refresh waits for the next one: up to 16.7 ms at 60 Hz and 8.3 ms at 120 Hz. If the PC moved its capture to match the TV, part of that wait would go away ([#255](https://github.com/BlackBearRevived/ProsperoLight/issues/255)). No PC program does this for ProsperoLight yet. To see how much it could save on your setup, ProsperoLight measures the wait.

Turn on **Settings → Diagnostics → Diagnostic logs**, stream moving content for a few minutes with V-Sync on, and end the stream. The log then has one line starting with `Refresh wait:`. It needs a fixed 60 or 120 Hz output and a frame rate that divides it evenly. PyroWave also needs **Paced**, with frame generation and upscaling off. There is no line with active VRR.

| Field | Meaning |
| --- | --- |
| `frames`, `unknown` | Pictures measured, and pictures whose refresh could not be determined |
| `mean_us`, `p50_us`, `p95_us`, `p99_us`, `max_us` | Time from ready to the refresh that showed the picture. The percentiles are rounded up to 0.5 ms |
| `window_mean_us` | The same mean over complete groups of 64 pictures |
| `synced_mean_us` | An estimate of that mean if the capture were moved once per group, so that at least 95% of the pictures arrive `margin_us` or more before a refresh |
| `possible_gain_us` | The difference between the last two: the most that moving the capture could save |
| `clock_restarts` | How often the refresh counter did not match the expected rate. Do not trust the line if this keeps growing |

The estimate assumes that the game renders later when the capture moves later. If it does not, the PC only sends an older picture and nothing is gained. For H.264 and HEVC the wait includes drawing the picture. The values come from software counters, not from the HDMI signal, so use them to compare streams with the same codec.

## Reading the statistics overlay

Press **Touchpad + R1** or choose **Statistics** in the stream menu to cycle through Compact → Detailed → Graphs → Off. Under **Settings → Diagnostics**, turn off **Statistics graphs** to skip Graphs or change **Graph window** from 5 seconds to 2 or 10 seconds.

### Graphs

Read left to right, newest samples on the right. The numbers are minimum, average and 99th percentile in milliseconds. A single spike may exceed the 99th percentile. Bars stop at the top of the chart but summaries use full values.

- **Frame time** measures the interval between unique frame submissions on the CPU. The line marks one frame at the requested stream rate (8.33 ms at 120 fps). Yellow ticks indicate repeats and red ticks indicate pictures discarded before display. The chart spans three frame intervals.
- **Network jitter** shows the absolute difference between successive network frame enqueue intervals and the requested frame interval. Red ticks flag gaps or failed recovery and green ticks flag FEC recovery. Host pacing also affects spacing. The chart spans two intervals.
- **Decode time** shows native decoder work or PyroWave decode time against the same one-frame budget. The chart spans three intervals.
- **Latency estimate** samples the Detailed view's estimate on each presented picture. The chart spans 100 ms. One-second averages smooth short stalls.

**Draw** reports the previous graph redraw's CPU cost in microseconds, excluding GPU blending. To check pacing, compare the same stream with Graphs hidden and visible in each pacing mode. After a brief network interruption, look for a gap followed by tall frame and jitter bars when pictures resume.

### Detailed

Rows are grouped from the host to the screen:

| Row | Shows |
| --- | --- |
| **Stream** | Stream size (and output size if scaled), codec with 4:4:4 and bit depth as Moonlight names them (`HEVC 10-bit HDR`, `PyroWave 4:4:4 10-bit HDR`), host send rate including frames lost on the network; slices for H.264/HEVC. |
| **Output** | Refresh rate; for PyroWave the measured rate plus the HDMI mode when they differ, e.g. `60.78 Hz (mode 119.88)`. Pacing, VRR timing profile, and under active VRR the repeat factor and scheduler target (`3x 90.00 Hz`). `(VRR refused)` marks a fixed-refresh fallback. |
| **Frames** | Rates that arrived from the network, decoded and newly displayed; PyroWave adds flips per second including VRR repeats. A `net` rate below the Stream row's host rate means frames are being lost on the way. |
| **Net** | Round-trip time, 10-second average and peak bitrate, packets per second. |
| **Loss 60s** | Over the last 60 seconds: lost packets (PyroWave) or the share of frames lost (H.264/HEVC), packets FEC recovered (`fixed`) and could not recover, invalid packets. A burst leaves the row a minute later, so a number here means recent loss. Session totals are in the end-of-stream log lines. |
| **Decode** | Decoder, average decode time (plus p95 for H.264/HEVC) and load. |
| **Drops** | Share of the last second's frames never shown, like Moonlight's frames dropped due to network jitter (H.264/HEVC: decoded frames superseded before display; PyroWave: arrived frames dropped). H.264/HEVC add the share of the same second's frames the decoder backlog discarded. PyroWave adds rejected and partial frames and failed flips (`bad flips`) counted over the last 60 seconds, like the Loss row. Session totals stay in the logs. |
| **Host** | Host processing time reported in each frame: average, minimum and maximum over the last second. |
| **Arrive** | Time from a frame's first packet to its last; at high bitrates this is often the largest delay. |
| **Queue** | Decoded frames waiting and how long they waited. |
| **Present** | Render or submit time and the wait before submission (average/maximum over the last second), and the pacing reserve. |
| **Latency** | Sum of Host, half the RTT, Arrive, Decode, Queue, wait and render averages over the last second. It is an estimate that excludes controller input and the TV's own processing. |
| **Capture to display** | Only with a PC that sends capture times. The measured age of the picture when it is shown, with its uncertainty, and its four parts. See [Capture to display](#capture-to-display). |

Decode, Drops shares, Host, Arrive, Queue and Present cover the last second, so a spike leaves them a second later. Counters above 99999 are shortened to `K` or `M`, and times of 100 ms or more drop their decimals, so every row stays within the overlay.

The compact style keeps one line for the couch: displayed frame rate, resolution and codec, the Net row's bitrate, the Latency row's total with the host's processing time (`enc`), the decode average (`dec`) and the RTT, then frame loss. For example `120.0 FPS  2160p PyroWave HDR  937.0 Mbps  total 12.7 ms: enc 1.6 dec 0.3 RTT 1  loss 0.00%`. `enc` and `RTT` read `N/A` until the host and the network have reported them, and the total leaves them out until then.

### Capture to display

The **Latency** estimate adds up separate averages and guesses the network's share from half the round trip. **Capture to display** measures instead: the PC sends the time it started to capture each frame, and ProsperoLight matches the PC's clock to its own with a small message about every 0.6 seconds. For example `18.40 ms +-0.45 | PC 5.10 | network 4.20 | decode 3.10 | wait 6.00`, averaged over the last second:

| Part | From | To |
| --- | --- | --- |
| **PC** | Capture starts | The PC sends the frame |
| **network** | The PC sends the frame | All of it has arrived |
| **decode** | All of it has arrived | The picture is decoded, including any wait for the decoder; with PyroWave also drawn |
| **wait** | The picture is ready | VideoOut shows it |

The number after `+-` is the largest error the clocks allow, plus the time between two checks of VideoOut with PyroWave. It moves time between the PC and the network as well as the total. Compare two settings only when they differ by more than this.

It does not include the TV's own processing or the controller's input delay. Use a camera or a latency tester for those.

The row is missing, not guessed, when the PC does not send capture times, for a moment after connecting, after the PC slept or its clock jumped, and while the uncertainty is above 20 ms, as on a connection with a round trip above about 40 ms.

The PC must offer capture timing version 1 (`x-ss-video.captureTiming:1`). In December 2026 the source of Moonshine and Amaterasu has it. Sunshine, Apollo, Vibepollo and Vibeshine do not have it yet, and keep the other statistics. Capture timing is used only over the encrypted control connection.

The report after a stream (`performance-last.json`) has the same parts for the whole session under `capture_to_display`. PyroWave writes them to the log as `PyroWave capture to display`.

## Comparing 4K upscaling

Follow the [1080p60 to 4K setup](USER_GUIDE.md#4k-upscaling). At 60 Hz leave frame generation Off. Compare upscaling Off with Bilinear, then compare the enhanced filters against Bilinear. At 120 Hz compare Hold with LSFG Quality using the same filter. Keep bitrate, decoder, scene and overlay constant. Disable split preview for timing comparisons.

For a stable 60 FPS source on a constrained network, try LSFG Quality with LS1 Quality at 4K120. If scaling costs too much, try LS1 Performance or Adaptive luma. If interpolation is the bottleneck, try LSFG Performance. For quick input response, use Hold or turn frame generation off. See the [PS5 timing sample](UPSCALING.md#ps5-comparison).

At 120 Hz each refresh lasts about 8.33 ms. Check **Detailed** statistics for the effective filter, real and generated rates, and their average scaling GPU times in microseconds. A low average can hide missed deadlines. Check the [session timings](UPSCALING.md#latency-and-hardware-gates) and missed refreshes before increasing sharpness. FSR at zero skips a full 4K sharpening pass. Adaptive luma and bilinear use one scaling pass.

## Practical tuning sequence

1. First get a stable **1080p60 or 1440p60 HEVC** stream with a moderate bitrate and a wired LAN.
2. Use the performance overlay (**Touchpad + R1**) to watch received/displayed FPS, stream bitrate, decode time/load, packet recovery/loss, decoder backlog and presentation wait separately.
3. Increase resolution or FPS **one at a time**, and reduce bitrate if the decoder stops keeping up. Avoid H.264 4K120 as a baseline pacing test because decoder load can obscure presentation behavior.
4. If you have a suitable TV, test **Paced+VRR** and compare low-motion, static and return-to-motion scenes. Use Balanced first; select Low Latency when responsiveness matters most, or Smooth if repeatable client-side readiness jitter is visible.
5. When something stutters, record whether it was caused by network packet loss, decode pressure, dropped/late pictures, or TV refresh variation. Do not treat the VideoOut software counter as a physical HDMI timestamp.

For reproducible comparisons, follow the [frame-pacing test matrix](PACING_TEST_MATRIX.md) rather than relying solely on subjective comparisons from unrelated games.

VideoDec2 startup is stream-aware. The old `EXPERIMENTAL_HOST_DPB` switch no
longer selects a fixed four/six-slot allocation. Inspect stream-required DPB,
configured native capacity, allocation bytes and lifecycle counters separately.
See [decoder lifecycle validation](design/VIDEODEC2_LIFECYCLE.md) for Test Lab
profiles and first-ready/decoded/presented software-clock interpretation.

After a lost H.264 or HEVC frame the PC sends a full keyframe. Builds that try to
recover without one, and how to compare them, are in
[loss recovery](design/LOSS_RECOVERY.md).
