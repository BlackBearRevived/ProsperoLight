# Post-decode frame generation for Moonlight streams

**[Native LSFG 2×](LSFG.md) is the primary experimental path for [issue #189](https://github.com/BlackBearRevived/ProsperoLight/issues/189).** It interpolates between decoded pictures before presenting the newest real image. This improves continuity at the cost of some delay. It uses a private copy of Lossless.dll on the PS5. Try **LSFG Quality**, then **LSFG Performance**. Without the DLL, start with **Hold**. See the [recommended order](USER_GUIDE.md#recommended-order).

The sections below document the earlier **P2 Predict** experiment and its shared decoder adapters. Predict extrapolates into a free refresh without waiting for another input picture. Its image scores and timing model describe that experiment only. Both modes start disabled. The hardware decoder import and the transition between the two PS5 display owners have since run on the console with [LSFG](LSFG.md#hdr10-gameplay-results). Predict still needs its own console measurements.

Shadow and Predict require 8-bit SDR. Hold, Redraw and both LSFG profiles also accept HEVC Main10 and PyroWave 10-bit SDR or HDR10. See [ten-bit presentation](LSFG.md#ten-bit-presentation) for color processing and hardware checks.

## P2 presentation policy

Give the next real picture priority. On a free refresh after real picture A, predict where visible features of A will be using the two most recent **real** pictures. If input, timing or motion is uncertain, continue to show A. Never wait for B to generate an intermediate picture. Never feed a prediction back into the history.

At 60 FPS the nominal separation of A and B is 16.67 ms. The extra refresh on a 120 Hz screen is just 8.33 ms after A. An interpolator using A and B can show the correct time order only if B is ready early enough, or the presentation of real pictures is delayed. Showing B first and then inserting a picture representing an earlier instant can make motion reverse. A model can improve image quality while still being a poor match for the desired presentation schedule.

This is a choice about availability of information. A causal neural predictor could also consume this history in the future. The current implementation requires no training, proprietary runtime or server-side changes.

## Data flow

```text
H.264 / HEVC  -> VideoDec2 -> leased NV12 slot -> Vulkan unpack --+
                                                                 |
PyroWave      -> Vulkan decoder -> decoded Y, U, V planes --------+
                                                                 |
                                     common SDR renderer <-------+
                                         |
                       fence -> real pacing -> real present
                                         |
                real-only history + motion search, if time permits
                                         |
                 confirmed real flip and unreserved next refresh?
                                 /                     \
                     optional predicted draw        hold real
```

| Component | Responsibility |
| --- | --- |
| [Decoded surface contract](../include/decoded_surface.hpp) | Describe the decoder-owned pool and a checked slot, including coded pitch and padded height. |
| [Native adapter](../src/pyrowave/native_session.cpp) | Import before surrendering AGC, own the display for the stream, track measured refresh, release each lease, and return only real flip receipts to the native counters. |
| [NV12 input](../src/pyrowave/video/nv12_source.cpp) and [unpack shader](../src/pyrowave/video/nv12.comp) | Bind the pool once. Read a leased surface in one compute pass on the existing real command buffer. Write the visible planes used by both adapters. |
| [Presenter](../src/pyrowave/video/decoded_presenter.hpp) | Share swapchain, real submission fence, picture calibration, overlay and optional redraws. Its producer hooks run only for real frames. |
| [Shared stage](../src/pyrowave/post_decode_stage.hpp) | Use the same history, dispatch, cancellation, timing, trace and admission code for all three codecs. |
| [Local flow](../src/pyrowave/video/flow.comp), [regional checks](../src/pyrowave/video/regional_motion.hpp) and [projection shader](../src/pyrowave/video/yuv.frag) | Combine two-way motion across several scales with the existing global pan controller. Reduce the displacement near stationary detail and untrusted edges, then composite the client HUD. |

### Storage and lifetime

The native worker takes the latest decoded mailbox entry. A valid 8-bit picture has a 2,048-byte Y pitch and 1,088 coded rows. Main10 uses 3,840 bytes per row for the same coded height. The UV plane begins after the padded Y rows. The visible crop is 1,920 by 1,080. The adapter checks allocation size, slot address, stride, geometry, memory type, alignment, buffer range and external-buffer capabilities. The PS5 driver must accept the decoder's actual allocation as coherent host-visible memory. Vulkan's host import contract and alignment limits are documented by Khronos. [Host pointer import](https://docs.vulkan.org/refpages/latest/refpages/source/VkImportMemoryHostPointerInfoEXT.html) and [alignment requirements](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceExternalMemoryHostPropertiesEXT.html).

The native producer completes decode before publishing a slot. Only the real GPU command reads that lease. The presenter waits for its real fence, submits the real flip, then returns the slot before optional analysis. A redraw samples the retained planes only. This avoids a CPU copy of the full frame and adds a GPU conversion pass for NV12. The [pinned PS5 Mesa import](https://github.com/mihawk-99/PS5_Mesa/blob/75238ae4db3249803df3deeba47340f6de27962e/src/amd/vulkan/winsys/ps5/radv_ps5_bo.c#L244-L273) checks the page boundaries and address range and asks the OS for GPU access. Its [platform layer](https://github.com/mihawk-99/PS5_Mesa/blob/75238ae4db3249803df3deeba47340f6de27962e/src/amd/vulkan/winsys/ps5/radv_ps5_platform.c#L947-L954) documents that operation for anonymous memory. H.264 and HEVC sessions on the PS5 have since played through this import from the actual direct allocation.

An unsupported configuration or failed import leaves standard native presentation available. A later setup failure requires complete Vulkan teardown and a successful display release before fallback. A failed handoff blocks another display owner. If the first Vulkan picture fails, the worker releases its decoder slot exactly once and switches to standard presentation on the next decoded picture after a clean display release. It leaves the saved mode intact. A release failure or a presentation failure after successful startup still ends the stream. Decoder reconfiguration joins the presenter before replacing any pool. A newer decoded frame can replace the startup lease during pipeline creation.

### H.264 and HEVC display handoff

The first VideoOut status can still describe the connecting screen. The native presenter samples the prior flip argument, count and submissions before drawing. It waits for a new submission and the matching real flip. It ignores an older owner’s higher argument or an unchanged argument/count pair during startup only. No subsequent picture can enter interpolation until that first real picture is confirmed. The first picture has a 100 ms deadline, because standard playback can still take over. Later pictures have 500 ms, the same as native presentation at 60 FPS, because a failure then ends the stream. Neither adds a frame queue or fixed delay.

With diagnostics enabled, check `debug-trace.txt` for `Native VideoOut confirmed`, `submit-error`, `skipped` or `timeout`. Compare the baseline with the observed argument, flip count, submissions, failures, ignored polls and elapsed microseconds. A first-picture fallback resumes ordinary playback without generated frames. To verify that LSFG itself worked, check the codec’s probe CSV for confirmed real flips and interpolated midpoints after startup.

### Timing and fallback

All modes are per-PC settings under **Video → Frame generation**. Logging only controls whether measurements are saved.

* Off preserves the usual codec path. Hold uses the shared renderer at 120 Hz. Redraw measures a second identical draw. Shadow runs the estimator and records opportunities. Predict can spend one eligible refresh on a forecast.
* Presentation uses the existing real-frame pacer. The prototype adds no frame queue, fixed lookahead or wait for a successor. GPU work, conversion, display handoff and contention still have costs.
* Eligibility requires a fixed measured refresh. On native video, a full one-second sample is required before predictions can start. Input release or reversal can veto a draw. Stops, recovery epochs, incomplete pictures, missing confirmations and stale analysis prevent unsafe reuse.
* The stage admits optional work only while the source queue is idle. It reserves 2.5 ms for the draw and submission margin, bounds motion work to 1.5 ms, rechecks the real flip argument, refresh counter, input and mailbox, and uses a zero-timeout swapchain acquisition. Once acquired, the GPU submission must retire. A new frame can still arrive during that interval.
* A real frame remains the only pacing anchor. Extra flips have separate arguments, times and counters. Trace rotation is independent for each codec.

### Forecasts

The global pan fit still uses 144 block matches on a 16 by 9 grid. The first regional implementation (P1) grouped those matches into 24 areas. It had little evidence for many fast turns. The second implementation (P2) keeps the global fit and computes a separate velocity field on the same two real pictures.

* The history shader reduces luma to 480 × 270, 240 × 135, 120 × 67 and 60 × 33 in one dispatch. Only complete footprints contribute to the smaller mip levels.
* A second search runs 60 × 34 [pyramidal Lucas–Kanade](https://graphics.stanford.edu/courses/cs448a-00-fall/bouget00.pdf) tracks from the current picture into the previous one. It checks texture, error against holding still, motion extent, and the return trip back to the current picture. Both directions use the same pair. The next source picture is never an input.
* The two searches share the existing analysis submission and fence. Local flow uses another 8,160 bytes after the global results in the same buffer. A zero word denotes no correspondence. The CPU groups valid tracks into six by four areas. Each needs at least nine samples, limited disagreement and compatible motion in a preceding pair. Missing or discontinuous observations reset confidence.
* When no global forecast is selected, the draw can reuse the field directly. A mask, region count and time fraction travel with the pan constants. The shader interpolates supported vectors and checks both ends of the warp. The fraction never exceeds half a source interval. This adds GPU work to analysis even when the controller ultimately holds. No separate queue or future-picture wait is added.

A regional run needs at least eight supported regions to begin. A run that reached the correct intervening refresh can continue with five. Shadow uses the preceding simulated decision for this check. Recovered global pans and regional forecasts cannot be drawn together. Sampling confidence falls near borders, occlusions or details better explained by holding still. The overlay is composited after warping. The game's own HUD is already part of the video and can still be distorted.

Fast turns outside the search range, incompatible moving layers, newly uncovered surfaces and genuinely unpredictable stops remain difficult. A low aggregate error can coexist with objectionable flicker. Inspect the fraction of sustained runs and the length of holds as well as per-picture error.

## What other projects teach us

| Project | Evidence and decision |
| --- | --- |
| DELOS Tide | Closest match for this client. Conventional decoders and PyroWave share the output stage. Tide distinguishes genuinely new pictures from encoded repeats. Its main interpolation schedule intentionally delays real pictures. On drivers with only [Qualcomm frame extrapolation](https://registry.khronos.org/OpenGL/extensions/QCOM/QCOM_frame_extrapolation.txt), it can forecast beyond the newest real picture and damp that forecast during a slowdown. The portable estimator searches several luma resolutions. [Ordering, timing and fallback](https://github.com/DELOS-STREAM/DELOS-android/blob/7466739a2e34a0c71bb4ce2eece97b1e0169741c/docs/FRAME_GENERATION.md#L9-L65) and [motion estimation](https://github.com/DELOS-STREAM/DELOS-android/blob/7466739a2e34a0c71bb4ce2eece97b1e0169741c/docs/FRAME_GENERATION.md#L116-L150). |
| Moonlight V+ on Android | The decoder can switch from direct presentation to an image reader. Its Vulkan path suppresses bad cadence, warms history after bypass and supports different enqueue orders. The closest precedent for this project is the separation of the decoder and the presentation stage. [Decoder output](https://github.com/qiin2333/moonlight-vplus/blob/00a71142dde1de6b331b24f3df392ff7dca040cf/app/src/main/java/com/limelight/binding/video/MediaCodecDecoderRenderer.kt#L1136-L1160) and [frame generation pipeline](https://github.com/qiin2333/moonlight-vplus/blob/00a71142dde1de6b331b24f3df392ff7dca040cf/framegen/src/main/cpp/framegen_pipeline.cpp#L3112-L3463). |
| Moonlight for Apple Silicon fork | The fork estimates motion from video, filters vectors and protects UI. The MetalFX branch can present an intermediate texture before the current real picture. This reinforces the value of masking and the need to audit real presentation times. [Motion processing](https://github.com/AyberkA0/moonlight-macos-framegen/blob/309b18be3b793e6badceb8007df3b18387b2fff3/app/shaders/vt_renderer.metal#L139-L262) and [display scheduling](https://github.com/AyberkA0/moonlight-macos-framegen/blob/309b18be3b793e6badceb8007df3b18387b2fff3/app/streaming/video/ffmpeg-renderers/vt_metal.mm#L3051-L3206). |
| ProsperoEden with Lossless Scaling | The PS5 port already handles a user-installed DLL and shader translation/cache status. Eden's renderer queues generated images before presenting the real one. A future buffered comparison could reuse that integration experience. [ProsperoEden settings](https://github.com/BlackBearRevived/ProsperoEden/blob/main/docs/SETTINGS.md#frame-generation), [PS5 setup](https://github.com/BlackBearRevived/ProsperoEden/blob/main/headless/main.cpp#L1170-L1241) and [upstream present order](https://github.com/eden-emulator/mirror/blob/67bada77f8a43a90da2e94e89b8e7da73c256989/src/video_core/renderer_vulkan/renderer_vulkan.cpp#L225-L244). |
| MAKO and lsfg-vk | MAKO separates admission, recovery and retirement of real and generated submissions. lsfg-vk describes skipped frames and latency when relying on V-Sync alone. Here, an extra draw must pass a refresh reservation check even if GPU time is available. [MAKO presentation](https://github.com/eugeniosegala/MAKO/tree/118f9a7bb16a38dca461dc2b61f4db6ca3549864/engine/mako-render/src/swapchain/present) and [lsfg-vk pacing](https://lsfg-vk.dev/docs/configuration/pacing-modes/). |
| PS5 MihawkGen | Its author describes computing intermediate images from two colour inputs on a PS5. This is directly relevant to image-only interpolation. Its reported speed is specific to that implementation. We have no corresponding hardware result for this streaming path. [Project and evaluation](https://github.com/mihawk-99/PS5_MihawkGen/blob/c57232a9f16bcb6df5fe07c9bb631518f2b1cc0e/README.md). |
| AMD FidelityFX | AMD's [optical flow stage](https://gpuopen.com/manuals/fidelityfx_sdk/techniques/optical-flow/) uses a luma pyramid, scene change detection and coarse-to-fine refinement. The engine-integrated method combines optical flow with game data such as depth and motion vectors. The stream here lacks those inputs. UI composition and accurate presentation pacing still apply. [Frame interpolation](https://gpuopen.com/manuals/fsr_sdk/techniques/frame-interpolation/) and [swapchain pacing](https://gpuopen.com/manuals/fsr_sdk/techniques/frame-interpolation-swap-chain/). |
| GFFE research | GFFE predicts future pictures and treats disocclusions explicitly. The authors still take depth and engine motion vectors for each rendered source picture. Only the extrapolated pictures get to omit the game buffers. A normal Moonlight client cannot supply those inputs. Our block search and analytical optical flow work on decoded luma. [GFFE, section 3.1](https://arxiv.org/html/2406.18551v1#S3.SS1). |

### Why P2 evaluated prediction separately

[Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/) supplies proprietary frame generation. The [LSFG implementation](LSFG.md) follows ProsperoEden's approach to a private integration. The scheduling issue remains even if a two-input interpolator costs zero GPU time. Test this with `interpolation-room.py` below before deciding whether to accept a buffer. No DLL, shader cache, proprietary model or Steam dependency is included. Nothing in the replay measures LSFG itself.

The developer reports that LSFG 4 spends about 60% more GPU work on the **first** generated picture on average than version 3.1 and makes later pictures cheaper. A 60 to 120 FPS stream needs exactly one extra picture. Those later savings do not apply to this target. The published figures concern the vendor's own test setup. The file version of a locally installed DLL alone cannot establish the available models or their speed on PS5. [LSFG 4 announcement](https://store.steampowered.com/news/app/993090/view/364392227660628556?l=english).

The [lsfg-vk 2.1 release](https://lsfg-vk.dev/blog/release-v2.1.0/) supports multiple models. Its author measured [lower 2× cost for 3.1 on their hardware](https://lsfg-vk.dev/blog/lsfg-4-hdr-and-matrix/). For a separate buffered trial, log the chosen model and time the first extra picture. Score a repeat with the **same delay** as a control so the benefit of buffering is visible separately. Also compare input-to-display latency with the unbuffered path. Retain the same real-frame receipts and draw the client overlay last.

Two older pictures supplied to an ordinary midpoint interpolator yield an image from the past. To present after the latest real picture, an API needs an actual extrapolation mode or a distinct forward prediction step. If the next decoded picture happens to be ready early, its real slot still has priority.

## Build and verification

See the [Video settings](USER_GUIDE.md#frame-generation) for setup. Standard Vulkan builds include all modes. Use `make app LSFG=0` to build without the private-resource adapter, or `make app POST_DECODE_FRAMEGEN=0` for the standard codec paths alone. The per-PC setting is local. No host changes are required. Enable diagnostic logs to retain traces.

### Host tests

```sh
make test
make lint
python3 tests/test_post_decode.py -v
python3 tools/pyrowave/compile-shaders.py
```

The native test links the actual presentation worker and scheduler to stand-ins for device calls. It checks slot ownership, both codecs, failure paths, timing interruption, recovery and input vetoes. The offscreen test uses a real Vulkan device through Mesa lavapipe when the pinned headers and driver are installed. It poisons the old decoder slot after the real fence, verifies exact YUV and RGBA parity, and tests opposing pans at 12 and 40 pixels per source frame, a stop, reversal and a cut. It also measures errors within a static game HUD and on a hypothetical stop immediately after the last observed motion. These two cases can still fail visually. Shader regeneration requires glslangValidator and spirv-val. Use clang-format-18 for consistent checked-in headers.

### Build desktop Vulkan runners

Use the pinned dependencies from the project build. A Linux example with CMake, Ninja and a C++20 compiler follows. For a MinGW cross-build, set the system name to Windows, CPU to x86_64, C/C++ compilers to the POSIX MinGW variants and C++ flags to `-msse3`. Use the resulting `.exe` files from WSL with `--file-input` and an output directory on a Windows drive.

```sh
cmake -S tools/pyrowave -B build/post-host -G Ninja \
    -DDEPS_ROOT="$PWD/.deps/pyrowave" -DPOST_DECODE_RUNNERS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/post-host --target post-nv12 post-pyrowave
build/post-host/post-nv12 --nv12
build/post-host/post-nv12 --nv12-split
build/post-host/post-nv12 --nv12-wide
python3 tools/pyrowave/post-decode.py --nv12 build/post-host/post-nv12 \
    --pyro build/post-host/post-pyrowave --output results clip.mkv
```

The NV12 runner requires host-pointer import. The PyroWave runner needs a Vulkan driver supporting the **encoder** as well as the decoder. The standard eight-wide lavapipe configuration on the development machine cannot run that encoder. Use a supported physical GPU or run just the NV12 runner. Never use CPU Vulkan reference timings as a proxy for the console.

### Read the evidence

The gameplay tool expects 600 consecutive 1920 by 1080 frames at 120 FPS by default. It checks timestamps and hashes the converted 4:2:0 source. Only even frames are presented to the codecs. libx264 and libx265 run without B frames in a low-delay configuration with a 200 Mbps target. The desktop fixture packs their decoded pictures into a padded NV12 pool. PyroWave runs its own encoder and decoder with a per-frame budget. Recorded bitrate is reported separately from the target.

The host fixture uses the production Vulkan shaders with a simulated 120 Hz display, a 4 ms real-flip offset and a 500 μs mock redraw submission. It adds a small periodic submission perturbation. A held frame, a pan-only controller and a regional controller share every decoded input. Only after both decisions and any projections have finished does the runner read the original odd picture. Its display RGB is the withheld target. A skipped prediction counts as a hold. The metric is absolute RGB error averaged across all channels and pixels. Report results per clip including every hold, the fraction of targets in runs of 30 consecutive forecasts or longer, isolated draws, and individual regressions. To compare two implementations, reuse the same decoded bytes and check the held errors on every row. Identical inputs to an encoder can still yield slightly different decoded pictures across runs.

GPU timestamps describe the desktop device. `source_us` measures GPU unpack for NV12, or GPU decode for PyroWave. It excludes the native H.264/HEVC decode, CPU input packing, network, display timing and file operations. `history_us` and `search_us` measure motion work. `extra_us` covers a drawn forecast. `fit_us` in the desktop score is CPU time for the regional fit only. The console trace's `fit_us` includes both fits.

```sh
python3 tools/pyrowave/analyze-probe.py --codec h264 --warmup 3 --json path/to/performance
python3 tools/pyrowave/analyze-probe.py --codec hevc --warmup 3 --json path/to/performance
python3 tools/pyrowave/analyze-probe.py --codec pyrowave --warmup 3 --json path/to/performance
python3 tools/pyrowave/interpolation-room.py path/to/performance/*-probe-shadow.csv
```

Each active path writes a codec-prefixed file such as `h264-probe-predict.csv`. On native traces, `decoded_us` is a local timestamp when VideoDec2 finished and `unpack_gpu_us` is the conversion cost. On PyroWave traces, `decode_us` is GPU decode time. Only compare like codecs and settings. Check refresh verification, missing arguments, phase, real flip brackets, long real intervals, regional participation and the actual next-refresh rate. A projection request without an observed flip is unconfirmed. The `observed_runs` report for Redraw and Predict requires matching consecutive flip arguments and three neighboring refreshes in the order real, extra, real. An incomplete picture, missing ID, unverified refresh or missing receipt breaks the run. The last picture cannot close its own interval. The separate `shadow_admitted` count is a decision only.

The room tool counts pairs of adjacent, complete, confirmed pictures at verified fixed high refresh. It compares B's prepared timestamp with the early and late limits of the first refresh after A. A pair with no spare refresh is excluded. The zero-cost estimate deliberately favours interpolation by allowing an instantaneous draw with no presentation overhead or competition for a FIFO slot. Two counterfactual columns delay the display of **both** real frames by one or two refreshes while leaving B's readiness unchanged. This deliberately optimistic queue model shows how much buffering a two-frame interpolator might need. No such delay is applied to any player mode. The separate `history_slack` column checks a history-only forecast against a 2.5 ms draw reserve, current flip bracket and conservative real-slot floor. `history_before_next` also checks the observed next arrival **afterwards**. It is a retrospective sensitivity test. It does not predict motion, model the decoder switch or establish a PS5 frame rate.

### Check the movement on either side of a projection

Add `--steps` to the gameplay command to write a `.csv.steps.csv` file beside each score. These extra comparisons run entirely in the desktop scorer. For each pair of consecutive real pictures A and B, T is the withheld original image between them and X is the optional forecast or a repeat of A. A clip with 300 input pictures has 299 complete intervals.

The scorer compares the sizes of both RGB changes A → X → B with the reference changes A → T → B. It also counts cases in which the midpoint itself gets closer to T. A transition of the right size can still go in the wrong direction. The static-detail check counts pixels that vary by at most two codes per channel across A, T and B, then flags changes of at least 16 codes from A to X in any channel. This can reveal a disturbed game HUD or a stationary background. It does not identify UI elements or model perceived motion. Never interpret these measurements as a display-latency result.

## Offline evidence for the post-decode prototype

The desktop comparison used 53 five-second 1080p120 gameplay clips. Five clips were reserved for evaluation. Several clips revisit the same game or map. Each pair of builds used identical input, with matching held errors on every frame. The first build grouped the 144 pan matches into regions. P2 uses local flow. The table includes skipped targets as repeats. A win compares one draw with a repeat. A sustained target belongs to a sequence of at least 30 consecutive scheduled draws. The last column counts isolated draws.

| Set and codec | Targets | P2 drawn | Wins per draw | Error drop vs repeat | Drop vs P1 | Sustained | Singles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| All · H.264 | 15900 | 55.78% | 98.73% | 13.62% | 8.45% | 35.87% | 83 |
| All · HEVC | 15900 | 55.79% | 98.70% | 13.77% | 8.54% | 34.95% | 81 |
| All · PyroWave | 15900 | 55.58% | 98.68% | 12.70% | 8.00% | 34.98% | 89 |
| Reserved · H.264 | 1500 | 63.20% | 99.47% | 19.54% | 11.62% | 43.80% | 1 |
| Reserved · HEVC | 1500 | 63.47% | 99.26% | 19.72% | 11.73% | 43.87% | 1 |
| Reserved · PyroWave | 1500 | 63.07% | 99.26% | 16.58% | 10.16% | 44.00% | 1 |

The aggregate error, win rate, sustained coverage and desktop time checks passed for the full and reserved sets. The desktop limits were 1.5 ms at p95 for GPU analysis and 2 ms at p95 for a generated draw. These measurements use the GTX 1070 Ti under shared load. They do not measure Predict on a PS5. The shared H.264 and HEVC import and presentation path has since run on the console. End-to-end latency remains unmeasured.

The separate timing replay covered 32 historical PS5 PyroWave sessions. In the matching r81 Shadow motion scene, the next picture was ready by only 34 of 3,580 spare refreshes, even at zero interpolation cost. Holding real pictures for one extra refresh increased this optimistic upper bound to 3,567. A 1.5 ms processing allowance changed the counts to 31 and 3,501. A new H.264 or HEVC stream may have different timing.

On 17 source clips a separate offline CPU tracker compared two-sided optical flow interpolation with past-only prediction on the same H.264 pictures. The two-sided method changed absolute luma error by -14.06% relative to forecasting, assuming unlimited time. This measures a different information set. It does not evaluate Lossless Scaling. A direct quality comparison would need the actual model, an explicit presentation delay and a matching buffered baseline.

## Original P2 hardware plan

A first hardware qualification should isolate the new adapter. Compare Off, 120 Hz Hold and Shadow at identical stream settings. Check visual colour, crop, HUD, stable decoding, source-slot reuse, disconnect, reconnect, refresh mode and decoder recovery before enabling Predict. Compare Predict with Shadow for the same codec using matched footage and bitrate. Preserve every real flip, inspect p95 and p99 real-frame age and require improved sustained cadence without visible edge or HUD defects. A camera or other external measurement is required for input-to-display latency. No benchmark here deploys anything.
