# Architecture

ProsperoLight keeps the application boundary small and explicit:

```text
OpenGL launcher (main.cpp, src/launcher/)
        |
configuration, discovery, pairing, application control
        |
Moonlight stream coordinator (moonlight_stream.cpp)
   |                 |                 |
VideoDec2 -> AGC     Opus -> AudioOut   DualSense + USB HID -> Moonlight input
PyroWave -> RADV
```

`moonlight_stream.cpp` owns the live session and its cleanup. Video access
units are decoded by VideoDec2 into GPU-visible resources and handed to AGC for
presentation. The application does not copy decoded pixels through a CPU frame
buffer on this path.

While a stream is active, the same 4 ms input loop polls `libScePad`,
`libSceKeyboard`, and `libSceMouse`. Physical keyboard USB-HID usages are
translated to the Windows virtual-key values used by Moonlight Qt, while
physical mouse deltas, five buttons, and both wheel axes use Moonlight's native
input packets. Three shortcuts and, while the stream menu is open, every key stay on
the console (`include/keyboard_control.hpp`). The launcher reads the same keyboards
through `include/ps5_keyboard.hpp` and closes them before a stream opens them.
Key repeat remains host-driven. Teardown raises every tracked
key and mouse button before the connection closes so returning to the launcher
cannot leave input stuck on the host.

The stream menu's Send text page keeps its text in `include/send_text.hpp`, apart
from the panel's snapshot, and wipes every copy when the text is sent, the page
closes or the stream ends. `include/text_sender.hpp` sends it on a thread of its own,
so neither the input loop nor the presenter waits: typing goes through
`LiSendUtf8TextEvent` in parts of whole characters, and the clipboard through
`POST /actions/clipboard` on the PC's paired HTTPS port. The sender is stopped before
the connection closes. Logs carry the text's length and the result, never the text.

The AGC presenter selects its VideoOut target at the stream boundary. At
60 FPS, a 1080p stream uses two 1920x1080 buffers, while 1440p and 2160p use two
3840x2160 buffers; 2160p is presented 1:1 and 1440p is filtered by AGC. At 90
or 120 FPS, ProsperoLight retains the same resolution-aware output geometry.
The title advertises the high-resolution 120-Hz capability in `attribute3`,
then selects HFR through ordinary VideoOut request 15: 2160p/120 maps to the
native 3840x2160 119.88-Hz scanout and 1440p HFR is filtered into that 4K
target. This matches the public retail PS5 path and avoids restricted system
or VR output interfaces. The Connecting animation, TV-safe viewport, metrics
HUD, and stream keyboard use the same selected output geometry. Per-stream
teardown unregisters and releases the dynamically sized pool.

The launcher and all PS5-specific application integration are C++20, with
application interfaces named `*.hpp`. The proven Moonlight-compatible HTTP,
pairing, and RTSP implementation remains in `src/gamestream` as a C ABI
library; its `*.h` headers and the small PS5 C adapters deliberately retain
C-compatible names. Its upstream dependencies are pinned in `deps.json`, fetched by
`tools/deps.py` and compiled in their native languages. This is a dependency boundary, not a
second application architecture.

The launcher is three parts. `launcher_model.cpp` holds what is known (saved
PCs, settings, Sunshine's state, pairing) and every request to the network; it
draws nothing. `launcher_view.cpp` draws the four screens and their dialogs
with the widgets of the UI kit (ps5-homebrew-ui, fetched to `third_party/ps5-homebrew-ui`), reads the
model and asks it for things. `launcher_ps5.cpp` owns the console: the EGL
display of the ps5-opengl SDK, the controller, the audio port, the sounds and
registers the portable `launcher_artwork.cpp` decoder for box art. It uses static
libpng, libjpeg-turbo and libwebp with bounded allocations on the model worker,
without system image imports.
The model and the view have no console call in
them, so `tools/render-launcher.sh` runs both on a PC against a pretend
Sunshine network, checks their behaviour and writes a picture of every state.

The launcher checks the selected PC’s server status every five seconds. After a
failure it retries at one-second intervals, shows “Reconnecting” for the first
two failures, and marks the PC offline on the third. The sweep of other saved
PCs also requests server status.

On builds after 1.000.200, the launcher requests the selected paired PC’s app
list on first use, explicit refresh and reconnection, then once a minute during
steady operation. A failed app-list request leaves an online PC and its last
known titles available. A successful empty response clears the library.

Every request
(search, refresh, health check, wake, unpair, stop, box art) runs on one worker
thread, one at a time, because the compact NVHTTP transport has process-global
timeout/error state; pairing waits for that thread to be idle. The screen keeps
drawing while a PC is slow to answer.

Wake-on-LAN follows the same model/worker boundary. An authorized HTTPS
`/serverinfo` response may teach `moonlight_backend_snapshot_t` a valid
six-byte MAC (unpaired HTTP provides a zero placeholder);
`Model::Upsert()` persists it into configuration version 9 without letting
missing or malformed data erase a known value. `Model::can_wake_selected()`
requires a selected saved host that is known offline and has a valid stored
MAC; `Model::WakeSelectedHost()` queues a `wake` job carrying its own address,
HTTP base port, and MAC. The worker calls `moonlight_wol_send()`, which makes
one non-blocking pass over a deduplicated IPv4 target/port plan and emits the
102-byte magic packet. A complete send enters a separate packet-sent state and
schedules one-second health checks for at most 30 seconds; the sender contains
no sleep or retry loop and packet emission never claims that the PC woke. The
only automatic wake is `Model::ArmStartWake()`, called by the first launcher of
the process and by a forwarded start: if the selected PC's `wake_at_start`
preference is on, the first confirmed offline status queues one wake job. An
answer from the PC or another selection disarms it.

Sleep is the reverse, for hosts with Vibepollo's power actions. The paired
`/serverinfo` reply says whether the host has the request, can sleep and allows
this console (`GS_HOST_SLEEP_*`). `Model::SleepSelectedHost()` queues one
`sleep` job with the running app the player agreed to quit, or 0.
`gs_put_to_sleep()` quits that app only, asks for a token right before its use
and sends the POST once; it is never repeated, also when the answer is lost.
After that the model checks every second and keeps showing **Going to sleep**
until three checks have failed (offline) or the PC still answers after 30
seconds.

The launcher and the stream never own the display together. `main.cpp` runs
the launcher until the player starts a stream; the launcher then stops its
worker thread, closes its audio port and controller, deletes its graphics
objects and closes the EGL display, and only then does the stream open
VideoOut, the controllers and its own audio port. When the stream ends the
launcher is built again from nothing. After a stream above 60 Hz or in HDR the
display settles for 100 ms by default (`HFR_SETTLE_MS`). This build override
can extend the delay for televisions that require it; HDMI mode switching
may still take additional time. AGC is initialised once per process, by the
OpenGL runtime when the launcher draws its first frame; the stream's presenter
uses that initialisation.

A network drop is the exception to "the launcher is built again". The stream
reports why it ended (`include/stream_reconnect.hpp`), and for a lost connection
`main.cpp` runs it again with the same options and `resume_until_us` set, up to
60 seconds after the drop. That run waits for the PC to answer and then resumes
only if the same app is still running; it never launches or quits one. Its
connecting screen is the launcher's picture with the few rows that differ
replaced, captured before the first stream started.

The build creates minimal linker-only import stubs from
`vendor/ps5/sdk/stubs/*_link_stub.c` for PS5 system modules that are not in the
bundled SDK stub set. They only describe unresolved imports to the native
linker; the console resolves the actual system modules at run time.

`sce_sys/param.json` provides title identity and `contentVersion`; the launcher
reads the version from the installed copy and shows it in the header on every tab.

Every widget asks for a sound by what happened (the focus moved, a switch
flipped, a dialog opened), not by file name. The launcher plays those cues
from the recordings in `assets/audio/sfx/glass` (48 kHz signed 16-bit PCM,
`<cue>_NN.wav`) through a small mixer on its own AudioOut thread. The welcome
cue plays only when the app opens; returning from a stream plays a shorter
one. The thread is joined and the port closed before a stream starts.

Stream audio is independent of the launcher cues. Stereo uses two-channel
signed 16-bit AudioOut. The optional 5.1 mode negotiates Moonlight's standard
six-channel Opus layout (`FL FR FC LFE BL BR`) and writes it to PS5's validated
eight-channel AudioOut layout, with `SL` and `SR` zero-filled. If the
eight-channel port cannot be opened before negotiation, the session requests
stereo instead.

Decoded audio goes through `moonlight::AudioBuffer` (`include/audio_buffer.hpp`) to an
output thread that always gives AudioOut a full grain, so a late network never blocks the
decoder or stops the port. The buffer keeps about 13 ms on a clean link. Dropouts less
than ten seconds apart grow it, up to 150 ms, and it shrinks again after 30 quiet
seconds. What a Wi-Fi stall leaves behind is skipped once, with a crossfade, instead of
staying as delay. Hosts stop sending while nothing plays on the PC; a gap whose audio never
arrives counts as a pause and does not grow the buffer. `performance-last.json` reports
`audio_underruns`, `audio_silent_ms`, `audio_trimmed_ms` and `audio_reserve_ms_high_water`.
`audio_pauses` and `audio_paused_ms` are the part of the first two that were pauses; silence
that lasts until the stream ends is not among them.

## Where files are kept

`storage::Initialize()` (`src/app_storage.cpp`) is the first call in `main`,
while the process has one thread. It reads what an earlier version kept in
`/download0`, gives a resident upstream Lapy service a bounded opportunity and
otherwise sends its packaged one-shot helper to the local payload loader, and
settles every path in `storage::paths()`: the install folder for the app's own
files and `/data/prosperolight` for what it writes. It then opens the log. No
other source names a sandbox path; without access the same structure holds
`/app0` and `/download0`.

## Integrated video and input extensions

Explicit profile resolution in `stream_profile.hpp` selects native or PyroWave
callbacks. PyroWave owns Vulkan/RADV presentation after the connecting plate
releases AGC VideoOut; native video keeps the plate until the first picture.
Both backends use `frame_pacing.hpp`; decoder ownership and teardown remain
backend-specific. `ps5_dualsense.cpp` is the sole owner of additional pad handles
and extended controller feedback. See [PyroWave](PYROWAVE.md),
[DualSense](DUALSENSE.md) and [frame pacing](CONFIGURATION.md#source-clock-frame-pacing).

Native VideoDec2 now waits for bounded SPS acquisition on the pull decode worker.
Parsed stream facts drive DPB/resource planning; instance replacement joins the
presenter and retires GPU reads before freeing old surfaces. See the
[stream-aware lifecycle design](design/VIDEODEC2_LIFECYCLE.md) for ownership,
recovery budgets, API assumptions and validation boundaries.
