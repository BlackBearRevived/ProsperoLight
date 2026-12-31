# 1080p60 streaming on a 4K60 or 4K120 display

[Issue #187](https://github.com/BlackBearRevived/ProsperoLight/issues/187) explores local reconstruction for a bandwidth-limited connection. The PC still sends 1920 × 1080 at 60 FPS. ProsperoLight decodes once. With frame generation Off, the filter processes only real frames at 4K60. Hold requests 4K120 and repeats each real picture. With [LSFG](LSFG.md), history, flow and midpoint correction run at 1080p before each real or generated picture is scaled to 3840 × 2160. A generated picture can smooth motion but cannot supply a newer game response. Scaling cannot recover all the detail missing from the stream.

## Choosing a filter

See [setup instructions](USER_GUIDE.md#4k-upscaling) for the TV and stream settings. In **Settings → Picture calibration**, choose **Upscaling**. The saved choice applies across PCs for the current user. The **Next stream** panel shows what the current settings allow. A game override, negotiated signal, display mode or allocation failure can still change the result.

- **Off** is the default. It bypasses the optional filter and its adjustments. With frame generation Off or Hold, the ordinary presenter fills the chosen output. With LSFG at 4K, both pictures still need a bilinear resize from 1080p. Detailed statistics show that resize. Choose Match stream for 1080p output.
- **Bilinear** is the comparison baseline. It disables all three adjustments below.
- **AMD FSR 1** reconstructs edges and optionally sharpens the result. Start at 50. Set sharpness to 0 to keep edge reconstruction while skipping the sharpening pass.
- **Adaptive luma** enhances brightness detail in a single pass. Try this if FSR misses refresh deadlines. It uses the same 0–100 slider in steps of five.
- **LS1 Quality** and **LS1 Performance** use the optional private cache described below. These choices appear in 8-bit SDR when both private files are present. Sharpness selects a model in steps of 25.
- **Debanding** gently smooths small steps in gradients. Leave it off when comparing fine textures.
- **Split preview** displays bilinear on the left and the selected filter on the right of each real and generated picture. This samples the same resolved frame inside the final pass. The overlay stays at output resolution. Turn preview off before comparing GPU cost. Both switches default off and persist until changed.

## Diagnostics

Open **Detailed** statistics during playback. Check the actual output resolution and refresh alongside the incoming stream. The upscaling section appears only when the 4K path is running. It shows the active filter, applicable sharpness and enabled options. **Real** shows the real-picture rate and **Generated** counts confirmed midpoint flips. Hold and frame generation Off should show zero generated FPS. Repeated refreshes do not count as new pictures.

GPU values are average microseconds per draw for scaling and final overlay work, split by picture type. They update about once a second. Zero can mean no measurement yet. These numbers exclude decoding and LSFG motion processing. Use the session log for percentiles. Compare against bilinear at the same resolution, with identical overlay settings and the same scene.

## Optional LS1 setup

LS1 is spatial upscaling. LSFG generates intermediate pictures. You can use either LS1 mode with frame generation Off, Hold or either LSFG preset. The reference for the model layout is [MAKO’s LS1 implementation](https://github.com/eugeniosegala/MAKO/blob/118f9a7bb16a38dca461dc2b61f4db6ca3549864/engine/mako-backend/src/extraction/model_resource_validation.cpp). ProsperoLight implements its own Vulkan passes after 1080p composition.

The existing LSFG loader reads Vulkan resources. LS1 needs Direct3D shader translation, so prepare a private cache once on a Linux PC or WSL. Install Python with `pefile`, SPIRV-Tools and [Wine vkd3d 1.19](https://dl.winehq.org/vkd3d/source/vkd3d-1.19.tar.xz) with `vkd3d-compiler` on PATH. Use your own Steam 3.2.2.0 file. The helper checks the DLL identity, validates all 21 translated programs and accepts only the tested output digest. The older vkd3d 1.2 produced incorrect gradient values and is rejected.

```sh
python3 tools/pyrowave/prepare-ls1.py /path/to/Lossless.dll "$HOME/LS1.bin"
```

Copy the two private files to the console, outside the app folder. Never include either file in a package, commit or shared archive.

- `/data/prosperolight/lossless/Lossless.dll` (the same file as LSFG)
- `/data/prosperolight/lossless/LS1.bin` (484,644 bytes)

On stream startup ProsperoLight checks both files again. Invalid data, unsupported image formats or failed pipeline setup trigger the existing bilinear fallback. LSFG can continue independently if its own requirements are met. A saved LS1 choice uses bilinear for 10-bit SDR and HDR10. Check the effective method in Detailed statistics.

Quality uses three feature passes and one reconstruction pass. Performance uses one feature pass and reconstruction. Both use FP32 computation, a 4K signed feature plane and a 4K RGBA8 output before the final overlay pass. Total extra image storage including the 1080p source is about 63.3 MiB for Quality and 47.5 MiB for Performance. The graph adds GPU work within the existing submission. Check sustained frame pacing in the games you play.

## Developer builds

Standard Vulkan LSFG builds include the picker and default to `UPSCALE=auto` (Off until a filter is chosen). Existing version 1 profiles keep their selection and adjustments. Missing or malformed profiles use the build default. Use `make app UPSCALE=off` to omit the 4K path. Shader preparation needs glslangValidator and spirv-val. Run `make app UPSCALE=fsr` to change the initial selection when no profile is saved. CAS is a build-only reference. The four small AMD headers are pinned in the `upscale` dependency group. Use `make UPSCALE=fsr upscale-source` to prepare the shaders separately.

| Build option | Log ID | Processing after 1080p composition | Extra targets |
| --- | --- | --- | --- |
| linear | 1 | Bilinear control | 1080p |
| cas | 2 | AMD CAS resize and sharpen, strength 0.4, approximate gamma 2.0 | 1080p |
| fsr | 3 | AMD FSR 1 EASU and optional RCAS, default attenuation 1 stop | 1080p and 2160p |
| luma | 4 | Bilinear chroma with bounded directional luma enhancement | 1080p |

LS1 Quality logs as 5 and LS1 Performance as 6. Both can only be chosen in Settings, not as a build option.

At 8 bits, the one-pass filters use about 7.9 MiB of extra image storage. Two-pass FSR uses about 39.6 MiB. At 10 bits the FP16 intermediates require about 15.8 and 79.1 MiB respectively, before alignment and driver overhead. FSR uses explicit clamped texel reads in gather order. The initial textureGather variant crashed the software Vulkan driver. The luma experiment reduces gain on weak gradients, alternating strokes, saturated colors and high contrast. It caps the correction at 0.045 per channel and the local luma range. All variants apply the local overlay only at output size.

Use **1080p60**, **4:2:0**, explicit **2160p TV output**, **Paced**, **V-Sync on**, **Match PS5 display off** and fixed refresh. Choose frame generation Off for 60 Hz, Hold for real pictures at 120 Hz or LSFG Quality or Performance for interpolation at 120 Hz. Auto maps 1080p to 1080p. The 4K120 experiment excludes VRR, Shadow, Redraw and Predict. While **Match PS5 display** is on, the saved filter stays unused. Automated [Test Lab](TEST_LAB.md) sessions also ignore it so that their results do not depend on a saved setting.

## Processing and fallback

| Decoded signal | 4K display filter | Final processing |
| --- | --- | --- |
| H.264, HEVC or PyroWave 8-bit SDR | FSR 1, luma, LS1 or bilinear | 8-bit SDR |
| HEVC Main10 or PyroWave 10-bit SDR | FSR 1, luma or bilinear | Dither once at 4K for 8-bit output |
| HEVC Main10 or PyroWave HDR10 | Bilinear with LSFG still available | Apply the current HDR curve once to PQ codes before 10-bit output |

The SDR filters are bypassed on HDR10. CAS remains an 8-bit reference. Bilinear, FSR 1 and Adaptive luma work without private files when using Hold or frame generation Off. Off is available for every signal in the table.

The build flags below supply defaults. A valid saved profile takes priority.

- `UPSCALE_SHARPNESS=0..100` defaults to 50. At zero, FSR runs EASU directly to the display, skipping RCAS and the 4K scratch image. Luma at zero matches bilinear with debanding off.
- `UPSCALE_DEBAND=1` enables a spatial correction in the final SDR pass of FSR, luma or LS1. It defaults to 0. It fades out at transitions of three 8-bit steps, limits each correction to half a step and leaves the control unchanged.
- For example, `make app UPSCALE=luma UPSCALE_SHARPNESS=50 UPSCALE_DEBAND=1` enables both effects. Session settings are fixed before the swapchain opens. Changes require a new stream.
- If an enhanced filter fails to initialize, the presenter retries once with bilinear and retains source-sized LSFG. If that also fails, it uses ordinary output. A 4K60-only display keeps the selected compatible filter and skips generation. No allocation or mode change occurs between a midpoint and its real picture.

## Offline checks

After preparing the standard build and host tests, supply your own DLL. No DLL is included in the build.

```sh
python3 tools/pyrowave/check-lsfg.py --dll /path/to/Lossless.dll --validation
python3 tools/pyrowave/check-lsfg.py --dll /path/to/Lossless.dll --validation --upscale
python3 tools/pyrowave/check-lsfg.py --dll /path/to/Lossless.dll --validation --upscale --ls1-cache "$HOME/LS1.bin"
```

The Vulkan fixture uses scripted display feedback. At 59.94 Hz it opens a device with frame generation Off and checks three real draws, three fence waits and no midpoints for each filter and Off. At 119.88 Hz it exercises both LSFG modes. It records ordinary 1080p output and compares the source-sized real and corrected midpoint images before filtering, accounting for RGBA/BGRA channel order. Each sequence has four real pictures and one midpoint, with the same five production submissions and five fence waits. Readbacks and queue-idle calls belong to the test harness only. The first picture is a 2×2 box reduction of a synthetic native 4K grayscale chart. The remaining pictures use a colored moving pattern.

The profile checks verify each half of the split preview against its full-screen render for each enhanced filter and compare entire 4K readbacks from pitched native surfaces and normalized planar replay, including generated frames. They use poisoned row padding, a neutral ramp, asymmetric chroma and a moving bar. They also check a late HDR metadata update against the CPU tone curve and simulate a 59.94 Hz display and a failed 4K intermediate allocation. The native worker tests exercise H.264 and HEVC mode selection, pacing and fallback. These fixtures start at the decoder output or use mocked hardware. They do not test PS5 decoder firmware or physical HDMI timing.

Mean absolute error against the original chart, in 8-bit code values. Lower is better.

| Filter | Slanted edges | Thin strokes | Ramp |
| --- | ---: | ---: | ---: |
| Bilinear | 3.886 | 12.956 | 0.068 |
| CAS | 3.150 | 13.580 | 0.063 |
| FSR 1 | 2.263 | 10.427 | 0.056 |
| Luma | 3.074 | 11.901 | 0.057 |
| LS1 Quality | 2.389 | 9.765 | 0.050 |
| LS1 Performance | 2.677 | 9.972 | 0.196 |

FSR 1 leads on slanted edges. LS1 Quality has the lowest thin-stroke and ramp errors. Luma improves both edge tests over bilinear with one pass. CAS loses detail on the stroke test. These synthetic results cannot rank subjective gameplay quality, compression artifacts or temporal stability. Use the split preview to judge small text and moving edges in your own games.

## Compressed gameplay spot check

The optional `--luma-pairs FILE` argument to the upscale check inserts extra real pictures during Hold. Each record concatenates a packed 3840 × 2160 reference Y plane and its decoded 1920 × 1080 Y plane, both 8-bit limited range. The fixture supplies neutral chroma. It checks these pictures against the original 1080p presentation before filtering, then starts the same colored LSFG motion sequence.

For this check, take the 1, 2 and 3 second frames of the four earlier 1080p120 recordings (aggressor, oa_dm3, oa_dm5 and slow). Convert to limited Rec.709 luma and tile the four frames at each timestamp into a single 4K reference. Reduce by area to 1080p and encode each picture independently with libx264 at QP 24 and 36. The following mean absolute errors average the three mosaics per setting. The tiling exercises the 2× scale ratio on real content. It cannot substitute for native 4K video or a network test. QP is a compression setting, not a measured bitrate.

| Filter | QP 24 | QP 36 |
| --- | ---: | ---: |
| Bilinear | 3.023 | 4.661 |
| CAS | 2.848 | 4.622 |
| FSR 1 | 2.787 | 4.563 |
| Luma | 2.851 | 4.571 |
| LS1 Quality | 2.978 | 4.687 |
| LS1 Performance | 3.077 | 4.746 |

FSR 1 reduced mean error over bilinear by 7.8% at QP 24 and 2.1% at QP 36. Luma was within 0.008 code values of FSR at QP 36. The [PS5 comparison](#ps5-comparison) shows the GPU cost of the extra FSR pass. The six extra pictures brought each test sequence to eleven draws and eleven waits. Both LSFG presets and every filter matched the original 1080p picture bytes before scaling, including the generated midpoint. Bilinear stayed within one code value of the CPU reference after scaling.

### HEVC comparison

Using the same mosaics, area reduction and independent intra pictures, libx265 gave the following results. Compare filters within each column. The same QP in two different encoders does not imply equal bandwidth. These are decoded luma samples. The 10-bit checks use separate full-color fixtures.

| Filter | HEVC QP 24 | HEVC QP 36 |
| --- | ---: | ---: |
| Bilinear | 3.001 | 4.477 |
| FSR 1 | 2.726 | 4.346 |
| Luma | 2.822 | 4.369 |

FSR 1 reduced average HEVC error versus bilinear by 9.2% and 2.9% respectively. It is the first recommendation without private files. At QP 36, luma was within 0.024 code values and used one pass. The spatial metric cannot determine which one is smoother in motion.

## Latency and hardware gates

The display filter operates within the existing submission. It adds GPU work without another frame of lookahead, another submission, or a CPU wait. LSFG retains its own interpolation delay. A timestamp after 1080p composition and the existing end timestamp measure the filter and final overlay. The session log reports real and generated draws separately in microseconds, rounded down to 10 µs bins with overflow at 20 ms. Existing total render timing includes the source pass. Compare total GPU time to the 1080p build as well as to the 4K bilinear control.

Proposed limits versus 4K bilinear are ≤0.5 ms added GPU time at p95 and <1 ms at p99 for each picture type. Check actual flips, dropped midpoints and refresh misses across repeated identical runs. Confirm input-to-photon latency independently. Software Vulkan timings do not qualify a PS5 candidate.

## PS5 comparison

The earlier combined build (`848a987`) ran PyroWave 1080p60, 8-bit SDR, a requested 200 Mbps and LSFG Quality with sharpness 50, debanding off and split preview off. The TV reported 4K120. At a steady source rate the display recorded about 119.7 flips/s. Flips can include repeats. The tester preferred both LS1 modes, followed by FSR 1. That ranking is subjective.

| Filter | Median | p95 | p99 |
| --- | ---: | ---: | ---: |
| Bilinear | 0.11 | 0.18 | 0.27 |
| Adaptive luma | 0.23 | 0.29 | 0.39 |
| LS1 Performance | 0.56 | 0.73 | 0.74 |
| LS1 Quality | 0.82 | 0.97 | 1.00 |
| AMD FSR 1 | 0.89 | 1.01 | 1.09 |

Values are milliseconds of **real-picture scaling and overlay GPU work**. Only Adaptive luma met the proposed additional p95 budget among the enhanced filters in this sample. LS1 Performance cost less than Quality and made a good second choice. These measurements exclude input-to-photon latency. The independent 4K60 path and the new Off setting still need console verification.
