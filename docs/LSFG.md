# Native LSFG 2× for a 60 FPS stream

For [4K output](USER_GUIDE.md#4k-upscaling), use an optional spatial filter alone at 60 Hz or combine it with LSFG or Hold at 120 Hz. Both settings default to Off.

[Issue #189](https://github.com/BlackBearRevived/ProsperoLight/issues/189) now uses LSFG as the main post-decode experiment. It runs on the PS5 and shares the presentation path across PyroWave, H.264 and HEVC. It needs no changes to the game, host, Vibepollo or transport. Standard Vulkan builds include the [Video choices](USER_GUIDE.md#frame-generation). The saved per-PC preference starts Off.

For gameplay, try **LSFG Quality** first and **LSFG Performance** second. Without the DLL, start with **Hold**. It does not generate pictures. See the [recommended order](USER_GUIDE.md#recommended-order) for the other options.

## Compatibility

These are the supported inputs for the shared presenter. **Off** disables interpolation. A separate 4K filter can still process real frames at 60 Hz. Select **1080p60**, **4:2:0**, matching 1080p output (or explicit 4K for Hold and LSFG), **Paced** and **V-Sync**. Use fixed 120 Hz for all active modes. A per-game override can change eligibility.

| Stream | Hold, Redraw | Shadow, Predict | LSFG Performance, Quality |
| --- | --- | --- | --- |
| H.264, HEVC or PyroWave 8-bit SDR | Yes | Yes | Yes |
| HEVC Main10 or PyroWave 10-bit SDR | Yes | No | Experimental |
| HEVC Main10 or PyroWave HDR10 | Yes | No | Experimental |
| 4:4:4, other resolutions, other source rates, Unpaced, Paced+VRR or V-Sync off | Inactive | Inactive | Inactive |

The launcher skips unavailable selections. A stream that cannot start LSFG continues with real pictures. A 120 Hz TV signal alone cannot establish that LSFG generated pictures. Check the [console results](#hdr10-gameplay-results) for how to read the counters.

LS1 Quality and Performance are optional spatial filters under Picture calibration. They use the same private DLL plus a [separate LS1 cache](UPSCALING.md#optional-ls1-setup). LSFG alone does not require the cache.

## Private resource file

Use your own [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/) installation. The console reads one case-sensitive path.

```text
/data/prosperolight/lossless/Lossless.dll
```

The app creates the directory with the rest of its private data. Keep the file outside the checkout, packages and app installation. Updating the app leaves the personal file in place. The launcher checks for a regular file of the expected size. The stream verifies the exact bytes before translation. This candidate supports Steam file version 3.2.2.0, 7,521,280 bytes, SHA-256 `626b196d799606cd4250b7b29e04228692ab70cf56a5d1bbb56d748c8219f0eb`. A Steam update can require a new compatibility check.

The [ProsperoEden approach](https://github.com/BlackBearRevived/ProsperoEden/blob/a26ba788222465ec7fb94dc813958fc749734e07/headless/vulkan.cmake) and [pinned Eden passes](https://github.com/eden-emulator/mirror/tree/67bada77f8a43a90da2e94e89b8e7da73c256989/src/video_core/renderer_vulkan/present) provide the adapter. The PS5 reads the file as data and translates 25 FP16 shader modules in memory. No Windows code runs. Keep the private modules and caches out of source control and release artifacts.

## Build and check

Use the [normal prerequisites](GETTING_STARTED.md), glslangValidator and SPIR-V Tools. The post-decode profile enables LSFG by default. The pinned source dependency in `deps.json` can also be supplied with `EDEN_ARCHIVE=/path/to/archive.tar.gz`. The build verifies the archive before applying the patch in `patches/eden-lsfg`. No personal DLL is needed to build an app.

```sh
make test
make lint
make app POST_DECODE_FRAMEGEN=1
```

Use `LSFG=0` to keep Hold, Redraw, Shadow and [Predict](POST_DECODE_FRAMEGEN.md) under Video without Eden. Set `POST_DECODE_FRAMEGEN=0` to omit the feature. Use a prepared Linux checkout with a Vulkan 1.3 FP16 implementation, the Vulkan validation layer and the host test dependencies to check the native path.

```sh
python3 tools/pyrowave/check-lsfg.py --dll "/path/to/Lossless.dll" --validation --build-replay
```

The fixtures check invalid input, history isolation after a reset, signed motion, stationary and moving strokes under brightness changes, thin objects, abrupt changes, output overlays, real-frame equality, missing feedback and cleanup. The presenter test uses real Vulkan draws with scripted display events. The hardware decoder worker tests use simulated display and decoder ownership.

The optional `build/tests/lsfg_replay` executable takes the DLL path, a CSV output path and the flow percentage. Feed pairs of tightly packed 1920×1080 limited-range BT.709 I420 pictures on standard input. Each pair contains a decoded even tick followed by its withheld 120 FPS odd reference. A stream of N pairs has N−1 closed intervals. The scorer keeps the reference out of the engine. It evaluates every interval, including Hold when generation is suppressed. Scores include RGB absolute and squared errors, the two step sizes, stable-region changes and large errors. These are offline image tests.

## Ten-bit presentation

Both LSFG profiles share these experimental paths at 1080p60 4:2:0 with matching 120 Hz output. The normal eight-bit path retains RGBA8 history. The ten-bit paths use FP16 RGB history and an FP16 midpoint target. This increases memory use and bandwidth. It adds no pacing wait or extra queued picture.

1. **10-bit SDR** uses limited-range Rec.709 from HEVC Main10 or PyroWave. Apply picture calibration when converting to RGB. Dither once on the final 8-bit display draw so noise never enters motion history.
2. **HEVC HDR10** reads the VideoDec2 surface as 1,920 low-aligned ten-bit samples in 16-bit containers per row. Chroma starts after 1,088 coded rows. Unpack directly into normalized R16 planes on the existing presentation command buffer. Check the pool size, lease and format before use.
3. **PyroWave HDR10** supplies its decoded R16 planes directly. Both HDR paths convert limited-range BT.2020 to PQ-coded RGB, interpolate in that code space and apply the current HDR curve once on each final draw before the HUD. Output uses HDR10 ST2084 and a packed ten-bit swapchain. These paths use the existing shader resources and motion model.

The Vulkan fixture compares synthetic Main10 surfaces against equivalent planar input with poisoned padding. It checks all three channels of stationary ramps within one output code value, changes the display curve after startup and checks a moving bar at both flow scales. Physical VideoDec2 packing, HDMI signaling, display brightness and GPU timing require a PS5 run.

## What the presenter does

* Decode a real picture into Vulkan planes or a leased VideoDec2 NV12 or Main10 surface. Retain the overlay-free real history. Generated pictures never enter that history.
* For a consecutive A and B, generate the midpoint at 0.5 using the Eden performance passes at 50% (Performance) or 100% (Quality) flow resolution. The first two real pictures populate the feature history after startup or a reset.
* Verify a local translation within each 64×64 region using the two decoded endpoints. The search covers both axes, including half-pixel midpoints. The final draw checks local color agreement before correcting detail. Uncertain movement keeps the LSFG result.
* Protect fixed strokes such as a reticle by comparing the direction and strength of an edge in both real pictures. Allow small brightness changes from compression. Check the estimated translation to avoid holding repeated moving textures. Without reliable motion, require support from at least three nearby samples. The client's own overlay is composed last.
* A scene-change check can render B directly. The next interval also uses a real frame while history settles. This check is conservative and can miss visually similar cuts.
* Present the midpoint before B. Reuse the same decoded image to present B after observing the midpoint. A missing confirmation resets history. Two successive unconfirmed attempts suspend generation for the rest of the stream. Restart the stream to retry.
* A missing picture, partial picture or discontinuity invalidates the pair. Isolated source timestamp quantization can be bridged only when neighboring receipts support it. Queued work, late pictures or repeated pressure on the next refresh cause a real-only interval. A planned timing adjustment preserves motion history.
* No extra input queue, host marker or third future frame is required. Interpolation still delays presentation of B. Budget approximately one 120 Hz refresh (8.34 ms) plus processing compared with Hold. Slow display feedback can cost more. A fence confirms GPU completion. Only a VideoOut observation can confirm a display event.

## PS5 validation

Start with **PyroWave at 200 Mbps** to compare with the earlier console run. Keep the scene, stream, controller, TV mode and overlay identical. Use the same fixed 120 Hz TV input in game mode, VRR off and TV motion smoothing off. Enable 120 Hz output on the PS5. Confirm the actual refresh in the recording.

1. Set stream and output to 1080p, 60 FPS source, SDR, 8-bit 4:2:0, V-Sync on, Paced and diagnostic logging on. Choose the codec explicitly. Logging is only needed to collect measurements.
2. In **Settings → Video → Frame generation**, use **Hold** for a control. Play the complete 60-second motion scene and disconnect to retain its trace.
3. Select **LSFG Quality** and repeat. Then repeat with **LSFG Performance**. Verify the log reports the private path, 25 modules, the selected 100% or 50% flow and the LSFG probe mode. If the file is absent or the size differs, the launcher grays out both LSFG entries, skips them in the picker and shows the required location on compatible profiles. A failed stream initialization falls back to real pictures. Check the recorded mode before interpreting the result.
4. Watch the scenery, both crossings, reversals, fine text and aim point. Include a small amount of actual interactive play to judge responsiveness. Qualify H.264 and HEVC separately after the first comparison. The hardware decoder and display handoff require console testing.

For HDR10, set **Settings → Screen and Video → Video Output → HDR** on the PS5 to
**On When Supported**. Enable HDR on the host and choose **On** for HDR in
ProsperoLight's **Stream quality** settings. The PS5 can output SDR even when
the host sends HDR10.

Before comparing codecs, check the bitrate on the launch screen. Game settings
take priority over **PC settings → Bitrate** for the selected codec, followed
by the global **Stream quality → Bitrate**. The launch log records these
settings and the effective request in Mbps.

For ten-bit testing, start with HEVC Main10 **10-bit SDR**, then HEVC **On** and PyroWave **On** using known HDR content. Also check PyroWave **10-bit SDR**. Compare Hold and LSFG on each signal. Confirm 120 Hz, TV HDR only for **On**, neutral blacks, highlight detail, stable gradients and no alternating brightness. Check the trace fields `bit_depth`, `hdr`, `codec` and `selected_x100`. An SDR webpage alone cannot establish HDR highlight fidelity.

Keep each HDR test running for at least 15 seconds. Compare the detailed overlay
(`TV ?` for unconfirmed, `TV SDR` or `TV HDR`) with the TV's own signal information.
If the TV stays in SDR, disconnect and use 10-bit SDR with host HDR off.
Continuing playback alone does not confirm correct HDR output.

Copy traces out after disconnect. Each codec uses its own rotation. Both LSFG profiles share the LSFG trace names. Check `flow_percent` in the trace header to distinguish them. Analyze a full trace first, then use `--warmup SECONDS --duration 60` if the scene onset is known.

```sh
python3 tools/pyrowave/analyze-lsfg.py pyrowave-probe-lsfg.csv
```

Each row for B records the preceding midpoint. Direct A, midpoint, B evidence requires adjacent flip arguments and consecutive observed vblanks. The analyzer keeps FIFO estimates separate. A missing poll is inconclusive. Compare total coverage, uninterrupted runs, unused refreshes, pressure drains, real-picture age and missed confirmations. The new trace separates history and interpolation work from final composition using the same four timestamp queries. Approximately once per 60 generated pictures it counts regions that accepted a translation, out of 510. A value of −1 means unsampled. A region can still reject a correction at individual pixels.

Software time from client arrival to observation is an upper bound for part of the path. Input-to-photon latency needs an external measurement. Software Vulkan timings cannot establish PS5 GPU service time.

## HDR10 gameplay results

Two completed PS5 traces on `1c20c5a` used **LSFG Quality**, 1080p60 4:2:0, a 200 Mbps request and PS5 HDR **On When Supported**. Both reported HDR on the first VideoOut query, host HDR metadata and a median measured refresh of 119.88 Hz. The tester described both as smooth. The bitrate is the configured request. The traces cover different durations and source cadences.

| Measurement | HEVC Main10 | PyroWave |
| --- | ---: | ---: |
| Trace duration | 45.53 s | 21.15 s |
| Real pictures with a direct observation / recorded | 2,417 / 2,417 | 1,255 / 1,256 |
| Observed / submitted midpoints | 2,149 / 2,149 | 1,239 / 1,239 |
| Observed midpoints per real picture, full trace | 88.91% | 98.65% |
| Same ratio after excluding the first 10 s | 1,989 / 2,045 (97.26%) | 667 / 669 (99.70%) |
| Directly observed consecutive A, midpoint, B sequences | 2,114 | 1,234 |
| Midpoint GPU time, 95th percentile | 1.058 ms | 1.070 ms |

Use `analyze-lsfg.py` with no window for the full trace and with `--warmup 10` for the second ratio. Both runs confirmed every submitted midpoint. One PyroWave real picture lacked a direct observation. The HEVC source averaged about 37 FPS in the first ten seconds, so quoting only the later window overstates full-session coverage. A separate PyroWave session also showed variable input cadence and is excluded from this pair.

These runs establish HDR signaling and sustained interpolation during steady gameplay. They do not measure input latency, verify HDR luminance against a reference, or compare modes under identical conditions. A matched Hold run and a Performance run would be needed for those mode comparisons. Keep 10-bit support experimental pending broader display testing.
