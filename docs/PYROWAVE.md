# PyroWave / RADV integration

Build the complete client with `make app` (equivalent to `make PYROWAVE=1 app`).
`make PYROWAVE=0 app` excludes RADV and preserves a VideoDec2-only build.
PyroWave is selected explicitly in Settings; there is no automatic codec override.
All seven codec/range/chroma profiles were confirmed working by the console
reviewer after the HDR packing and AGC initialization fixes. The validation
report separates these results from untested resolution/bitrate combinations.

## Settings and profiles

Video bitrate is the Settings slider; while PyroWave is selected it reaches 1000 Mbps.
**Bitrate preset** can set it instead (`include/bitrate_preset.hpp`): see
[PyroWave bitrate and latency](PERFORMANCE_GUIDE.md#pyrowave-bitrate-and-latency).
The stream receives Mbps multiplied by 1000. Configuration version 8 preserves
migrations from the earlier versions, paired host entries,
audio, V-Sync and decoder preferences. Default chroma is 4:2:0; the PyroWave chroma
preference is retained while another codec is selected.

| Profile | Chroma | Depth | Range | Backend |
|---|---|---|---|---|
| H.264 High | 420 fixed | 8 | SDR | VideoDec2 |
| HEVC Main | 420 fixed | 8 | SDR | VideoDec2 |
| HEVC Main10 | 420 fixed | 10 | HDR10 | VideoDec2 |
| HEVC Main10 | 420 fixed | 10 | SDR (Rec.709) | VideoDec2 |
| PyroWave | 420 / 444 | 8 | SDR | RADV |
| PyroWave | 420 / 444 | 10 | HDR10 | RADV |
| PyroWave | 420 / 444 | 10 | SDR (Rec.709) | RADV |

Resolution uses 1080p/1440p/2160p; FPS offers 30/60/90/120 and Custom (30–120).
`ResolvedStreamProfile` separates Moonlight profile selection from the unchanged
nine-entry VideoDec2 configuration table. No PyroWave VideoDec2 mode is fabricated.

## Protocol and dependencies

moonlight-common-c stays at the upstream commit pinned in `deps.json`
(`94c65fd364d17b223f00a8763c9a5d94a66cb8dd`). `tools/deps.py` applies the reviewable patch
in `patches/moonlight-common-c/` when it fetches the source. It carries Nonary's independent-frame
negotiation, depacketization, record-start/lost-packet markers, critical-packet
metadata and partial-frame timeout/recovery. References: Nonary
`927eba9639f3c9b5037ab45fc0d6486e2a19b39f` and
`3bbe8e818b42a8a1dc3a1381149b7e818fbd33fd`. Unrelated haptics and keyboard changes
are excluded; upstream H.264/HEVC IDR-drop behavior is retained.

Each PyroWave profile requires its exact host capability bit. Only its single
VIDEO_FORMAT is offered. An absent or unknown DESCRIBE bitstream ID is an error,
not a fallback or warning. The decoder revision remains
`186f0393b77f7755953b5ecde994bb1cec2e4155` (ID `186f0393`). The check also accepts
`c0b997f8` (punktfunk's vendored revision): the commits between the two touch only
the Metal backend, the C API and build files, not shaders or bitstream code.

ANNOUNCE uses bitStreamFormat=3, stock chroma/dynamic-range attributes,
pyrowaveAdaptiveFec=0, pyrowaveAdaptiveBitrate=0 and pyrowaveFeatures=1.
Compression stays disabled. Sequence code 1 and other non-independent frames are
rejected. H.264/HEVC are manually available on ordinary Sunshine hosts.

Pinned PyroWave, Granite, Volk, Vulkan-Headers, PS5_Vulkan, PS5_Mesa and public
PayloadSDK revisions are pinned in `deps.json` (groups `pyrowave` and
`pyrowave-console`); PyroWave's own patches are in `patches/pyrowave/`. RADV patches
(`tools/pyrowave/patches/radv/`, applied by PS5_Vulkan's build to the Mesa it stages) cover startup
refresh measurement, explicit VideoOut handoff and HDR10 scanout. The VideoOut
WSI offers 3840x2160, 2560x1440 and 1920x1080 display modes, each with its own
set of VideoOut buffers, so the Output resolution setting reaches PyroWave too.
Build caches
and source downloads stay ignored. PS5 getaddrinfo/freeaddrinfo continue using
ProsperoLight's real libSceNet adapter rather than SDK failure stubs.

## Frames with lost packets

A frame that lost detail packets is still shown, with a little blur, if all its critical
packets arrived. The receive thread delivers it after a silence, once nothing is left in
the socket:

| Case | Delivered |
|---|---|
| Packets missing in the middle, last packet received | After 1 ms of silence, or 0.25 ms when the frame is due |
| Last packet missing | After 3 ms of silence, or when the frame is due, but never sooner than 1.2 ms after the last packet |
| A critical packet missing, or the stream has error correction | When the next frame starts |

Without the last packet, only the silence tells a lost packet from a late one. The host
pauses for about 1 ms between groups of packets, so the wait must be longer than that.
A frame is only "due" with Paced and Paced+VRR. Every new packet restarts the wait.
The limits are Nonary's (`patches/moonlight-common-c/0011-pyrowave-lost-tail.patch`, #249).

`tail_lost_frames` in the log's `PyroWave session summary` counts the frames of the second
row. Each also logs `Delivering frame ... tail lost`. To test on a clean network, build
with diagnostic logs and `LOSS_TEST_FRAMES=300`: one frame in 300 then loses its last
14 packets.

## GPU and presentation

Two threads take a frame from the network to the decoder
(`patches/moonlight-common-c/0010-pyrowave-receive-ring.patch`):

- `VideoRecv` only empties the socket. The console gives it a 512 KB buffer, about
  5 ms of traffic at 800 Mbps, whatever size is asked for. The thread reads each
  packet into one of 8192 buffers allocated when the stream starts, about 115 ms of
  traffic at that rate, and passes it on through a ring without locks or copies. It
  has a physical core to itself: the sibling CPU is left idle.
- `VideoAssemble` takes packets out as they arrive, recovers lost ones, assembles the
  frame and runs the callback below. The ring only fills while this thread is held up;
  it never delays packets on purpose.

At the end of a stream the log's `PyroWave receive ring` line has the most packets that
waited at once (`high_water`), the longest wait (`wait_max_us`) and the packets
discarded because the ring was full (`overflow_packets`). H.264 and HEVC still receive
and assemble on one thread.

The callback copies a frame into a queue bounded to two frames; a worker
consumes the newest frame. The parser validates dimensions, chroma, record bounds
and sequence identity. Every frame clears the decoder. Partial frames require
intact coarse blocks and the Nonary 90% readiness criterion. No new FEC algorithm,
temporal reuse, adaptive bitrate, RDO, encoder or AV1 work is included.

A frame is decoded into the app's own images as soon as the worker takes it from the
queue. Only the render after it needs a display image. Unpaced has three sets of these
images, with their own command buffers and fences, and does not wait for the GPU: if a
newer frame arrives while a decoded one waits for the display, the newer one is decoded
and the older one is never rendered. Paced and Paced+VRR have one set. They wait for the
GPU before they pace, so the previous picture is always finished, and their pacing policy
alone chooses which frames to skip.

The decoder keeps its own copy of the packets: its C API cannot decode from memory that
the app provides. The library allows two decodes in flight and waits for the older one
itself before it starts a third.

`tools/pacing-test/pyrowave_latency.py` reports the time from a frame's arrival until the
GPU finished it, and the wait for a display image, from the traces of a session.

SDR outputs three R8 planes; HDR outputs normalized R16 UNORM planes. 420 chroma
uses half width/height and 444 uses full width/height. The GPU shader expands
negotiated limited-range Rec.709 SDR or BT.2020 PQ HDR into RGB. PQ remains coded
through the HDR output, and there is no CPU image readback. Optional
[HDR tone mapping](PERFORMANCE_GUIDE.md#hdr-tone-mapping) rolls off highlights on the
PQ-coded RGB, with the curve of `include/hdr_tone_mapping.hpp`. The native HEVC presenter
applies the same curve through `tools/hdr-tone-mapping.s`, which
`tools/hdr-tone-mapping-shader.py` assembles into its pixel shader.

HDR scanout shares `ps5_videoout_formats.h` with the existing HEVC presenter,
using its 10-bit BT.2020/PQ VideoOut format with
`VK_FORMAT_A2B10G10R10_UNORM_PACK32` (red in the low bits). SDR uses BGRA8.
Moonlight's `setHdrMode` and `LiGetHdrMetadata` callbacks remain active.
Host HDR validation still applies. For HDR10, the shared presenter samples
VideoOut on real frames at most once a second. A failed or ambiguous query
leaves the display state unknown. After three seconds of stable output timing,
two consecutive SDR readings trigger one attempt per session to reapply the
existing PQ attributes to the active buffers. Playback and monitoring continue
even if the request fails. This does not tone-map HDR into SDR or force an HDMI
mode change.
The platform continues using its HDR calibration/output semantics as HEVC does;
no separate dynamic-metadata output implementation is introduced.

Fixed output requests the normal mode at FPS ≤60 and high refresh above 60.
Paced+VRR requests HFR-capable variable output at every FPS, or 59.94 Hz up to 60 FPS
with **VRR at 60 Hz**, and forces VSync;
its source-dependent repeat policy is shared with native H.264/HEVC. See
[frame pacing configuration](CONFIGURATION.md#custom-fps-and-low-rate-vrr-compensation).
Outside that mode, V-Sync Off
uses the same HSYNC mode as the native presenter, with an explicit VSYNC fallback
if the platform refuses HSYNC. TV safe scales the image within the existing inset.
Touchpad+R1 toggles GPU statistics; touchpad+L1 disconnects. Touchpad+Triangle
shows the existing keyboard layout through a GPU text overlay, including selected
key and shifted labels. Native controller/physical keyboard/mouse event handling
is shared with VideoDec2. VideoDec2 CPU settings
are retained but unavailable during PyroWave selection.

On disconnect, submissions stop, the worker joins and GPU work retires. Decoder,
swapchain, device and instance are destroyed; an explicit WSI handoff then stops
the flip thread, unregisters buffers, restores output mode, closes VideoOut and
releases direct memory before the launcher reacquires the display.

Logs: `debug-trace.txt` (under `/data/prosperolight/logs`, or `/download0` in
the sandbox) carries the session, VideoDec2/AGC and PyroWave lines, tagged `[session]`.
Stream-start and ANNOUNCE logs show
profile, format, resolution, FPS, bitrate, chroma, depth, range, backend and
bitstream. PyroWave GPU timing stays separate from VideoDec2 decode-load metrics.

## Console review

See [validation report and regression checklist](PYROWAVE-REGRESSION.md).
The console reviewer confirmed all seven profiles, correct PyroWave HDR colours,
keyboard, mouse, HUD and stream exit. Additional coverage is listed explicitly.
The AGC presenter uses the same `sceAgcInit(8)` version ABI as RADV and the SDK.

## Network and quality guidance

Use wired LAN for PyroWave and select a high bitrate appropriate to available
bandwidth. Above about 600 Mbps, packet loss usually comes from the host PC's
network adapter; see [PyroWave network guidance](PERFORMANCE_GUIDE.md#pyrowave-network-guidance)
for the adapter settings that brought 800 Mbps at 4K120 to near zero loss.
Bitrate entry permits 1–1000 Mbps but does not guarantee every setting is suitable
for every codec/network. Host encoder and rate control are unchanged.

The PS5's Ethernet port is gigabit. On a LAN, `apply_pyrowave_link()`
(`src/stream_network.cpp`) sends Vibepollo's `x-ss-video[0].pyrowaveLinkMbps=1000`
(`patches/moonlight-common-c/0005-pyrowave-link-speed.patch`). Vibepollo paces
PyroWave to the slower of its own link and this one, so a 2.5 or 10 GbE PC does not
burst faster than the PS5's port and its switch can take. The `network` diagnostic
line records it. The requested bitrate is left as it is: Vibepollo already fits packet
headers, audio and parity within it (an 800 Mbps request sent about 610 Mbps of video
at 4K120 in [#143](https://github.com/BlackBearRevived/ProsperoLight/issues/143)).

### Network test

**PCs → Test network** uses Vibepollo's UDP probe (`/pyrowave-udp-probe`, described in
its `docs/pyrowave-protocol.md`). `src/gamestream/network_probe.c` runs one probe,
`include/network_test.hpp` judges it and picks the next bitrate, and
`moonlight_backend_test_network()` joins the two.

- **Support.** A paired `/serverinfo` must answer 1 for `PyroWaveUdpProbeVersion`,
  `PyroWaveUdpHandshakeVersion` and `PyroWaveUdpProbeBurstVersion`. Vibepollo 2.0.1 is
  the first stable release that does; it sends them only when it can encode PyroWave.
- **Receiving.** The probe uses a UDP socket with the video stream's receive buffer
  policy. The PS5 opens the path first, so a stateful firewall lets the packets back.
- **A pass** needs at most 0.1% loss over the two seconds and 1% in any 100 ms, a median
  delay that grows by at most 2 ms from the first to the last quarter, and a PC that sent
  everything in time. Evenly spread packets must also have 99% within 4 ms of the
  quickest one. A result just over a limit is measured once more.
- **Search.** At most eight evenly spread probes, starting from the PC's PyroWave
  bitrate, up to 95% of the slower link. Then 95% of the best is sent in bursts, one per
  frame, at the rate Vibepollo paces a stream; it must pass twice in a row, and goes down
  by a fifth when it fails. 14 probes at most.

### Vibepollo items not adopted yet

Vibepollo's `docs/pyrowave-protocol.md` also describes partial-frame delivery callbacks.

## Linux build prerequisites

In addition to ProsperoLight's existing Clang/LLVM 18 toolchain, a clean RADV build
needs Ninja, Meson >=1.4 (CI pins 1.7.0), Bison, Flex, glslangValidator,
SPIRV-Tools, Clang development libraries, libclc and the matching LLVM/SPIR-V
translator development package. The Python environment used by Meson needs Mako,
PyYAML and packaging. `make host-deps` (`tools/install-host-dependencies.sh`)
installs all of them; the Python pins live in `tools/requirements-build.txt`, and
CI uses the same script. On Ubuntu releases after 24.04 the SPIRV-Tools
pkg-config file moved to `spirv-tools-dev`, which the script adds when available.
`make doctor` reports anything still missing.

Lint/host-test entry points fetch the pinned moonlight-common-c with its protocol
patch; console build entry points do the same and fetch the pinned GPU sources
(`tools/deps.py`, docs/DEPENDENCIES.md). Each checkout records its pin and patches in
a stamp, and `make deps-verify` reports any other change. No console/GPU is needed to compile the release artifacts.
