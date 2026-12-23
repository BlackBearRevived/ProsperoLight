# Native DualSense and multiple controllers

This describes the controller code in `src/ps5_dualsense.cpp`. It is independent of
the video codec in use.

## Existing path and new ownership

Previously `moonlight_stream.cpp` opened only the initial PS5 user's pad, sent
controller number 0 with an active mask of 1, advertised only analog triggers,
and left every feedback callback null. Its touchpad chords own local UI,
mouse mode and keyboard input.

`ps5_dualsense.cpp` now discovers the four logged-in PS5 users, preserves stable
controller slots, updates the shared active mask, and handles arrivals,
disconnection, reconnection and user logout. The existing primary-pad input path
retains all local chords. Every pad can end the stream with **Touchpad + L1** or
toggle the performance overlay with **Touchpad + R1**. Only the first pad toggles
mouse mode and the on-screen keyboard. Assign each extra pad to a different
logged-in user or guest so the app can read its input.

The stream thread is the only scePad-output writer. Dedicated per-controller workers
own blocking AudioOut calls. Network callbacks update
bounded per-slot state under a mutex; PCM uses a separate bounded packet inbox
and an atomic producer guard, without acquiring the pad or worker mutex. Teardown clears vibration,
trigger resistance, motion reporting and host lightbar color before closing
owned secondary handles. The existing primary handle remains owned by its
original input path.

## Implemented

- Four independently numbered controllers; analog sticks/triggers, D-pad,
  face/shoulder buttons, stick clicks, Options and the Touchpad button. The host's Back
  and Guide buttons are sent with Touchpad + L3 and Touchpad + R3; the console keeps
  its own Create and PS buttons.
- On builds after 1.000.200, both pad paths process button and contact changes in
  timestamp order. A press and release in one poll reach the host in sequence.
  Repeated samples with the same digital state use the latest analog reading.
- Two simultaneous touch contacts with stable IDs, normalized coordinates and
  down/move/up/cancel lifecycle. Local UI chords, mouse mode and intercepted
  system input cancel host touches and suppress feedback until focus returns.
- Host-requested accelerometer and gyroscope reporting, capped at 250 Hz.
  Public pad acceleration in g is converted to m/s² and radians/s to degrees/s.
- Gyro aiming on the first controller: its motion sensor stays on while gyro aiming
  or the host needs it. Every sample of a read is integrated over the pad's
  timestamps into relative mouse movement (\include/moonlight_gyro_mouse.hpp\).
- Independent left/right rumble, RGB lightbar and trigger vibration callbacks.
- Adaptive trigger translation from HID feedback (`0x21`), weapon (`0x25`) and
  vibration (`0x26`) effects into native PS5 commands, including all ten zones.
  Legacy `0x01/0x02/0x06/0x11/0x12` effects use a conservative approximation.
  Bow (`0x22`) uses resistance through the draw range and releases at the end.
  Galloping (`0x23`) uses a gentle vibration at the requested frequency. Machine
  (`0x27`) uses that frequency with the mean of the two requested amplitudes.
  These approximations omit bow snap-back, gallop rhythm and machine amplitude cycling.
  Rejected effects, including firmware calibration commands, reset the affected trigger to off.
- Vibepollo's validated `0x5601` version-1/format-1 PCM is copied into an
  owned bounded queue and rendered as native S16LE stereo on AudioOut vibration
  port **10**, index **0**, **48000 Hz**, **256-frame grains**. Left/right samples,
  polarity and order are preserved; no RMS/envelope conversion remains.
- Connection-level PCM support is advertised only if a native sink is ready at
  connection startup; each controller additionally advertises `LI_CCAP_HAPTICS_PCM`
  only when its own port opened and the state query reports two channels. Late
  startup beyond the 50ms preflight budget needs a stream reconnect to renegotiate.
- Native output failures withdraw local readiness, clear pending PCM and return
  to the host's remembered ordinary rumble after worker cleanup. Ordinary Sunshine,
  Apollo and non-PCM virtual controllers retain existing rumble/triggers/LED paths.
  Host protocol support is not a claim of physically verified waveform fidelity.

## PCM ownership, buffering and interruption

Each controller has a process-lifetime worker and preallocated queue, default
**3072 stereo frames (64ms)**. `PROSPEROLIGHT_HAPTICS_QUEUE_FRAMES` permits 256..4096
frames at compile time; the Balanced default starts with a 720-frame target,
at least 12ms of initial accumulation and a 16ms short-fragment timeout. A bounded packet inbox
keeps reception independent of pad/diagnostic mutexes. Incomplete
initial/final blocks are zero-filled after a bounded wait. The target is not a
measured end-to-end latency guarantee. Overflow discards queued backlog; an output
call stalled over 60ms clears accumulated samples and in-flight backlog on return,
retires its effect token and requires a fresh pad-owner acknowledgement. An absolute sample
clock accounts for time blocked in AudioOut and avoids adding a second delay
after batched driver calls. There is no resampling,
amplitude conversion, stale repeat, unbounded allocation or network-thread I/O.

Sequence arithmetic uses unsigned modular differences: duplicates/backwards packets
are discarded, forward gaps clear prior queued samples. After the nonzero effect drains and 60ms of nonzero inactivity elapses,
native ownership ends. Incoming zeros cannot extend it or restart native output;
the input sequence stays valid across idle silence. The pad thread zeros legacy motors and grants
ownership before the worker's first waveform; adaptive triggers and RGB stay live.
On native completion it restores the most recent host-requested ordinary rumble;
failed mode switches or motor writes remain pending for a later pad poll.
Public duaLib identifies haptics mode 1 and legacy rumble mode 2. The pad owner
selects mode 1 before native preflight/ownership and restores mode 2 for ordinary
rumble. Physical vibration and distinct sides were operator-confirmed; native/legacy
coexistence under game workloads still needs hardware acceptance.

Disconnect, suppression/system overlays, stream stop, user logout and slot reuse
invalidate an ownership epoch and clear PCM. Workers finish/close old ports before
opening a new user's port; a stalled old port never consumes the new epoch's queue.
Stop/disconnect do not wait for blocking AudioOut. A stuck driver can retain its
old port until it returns or the process exits; that slot cannot claim readiness
for a replacement device in the meantime. Counters and port return codes are logged
at the existing ten-second diagnostic cadence (RX/drop/duplicate/reorder/gap,
underrun/contention/output errors, separate overflow/inbox/stale/rejected/stall
counters, padded frames, input/dequeued frame totals, resumed-stream starvation frames and output calls), not on each packet. Counters are app-lifetime.

## Current scope

The [latency/coexistence follow-up](DUALSENSE_WAVEFORM_LATENCY.md) documents
compile-time baseline/experimental profiles, software histograms and the real-PS5
comparison. Balanced reduced software call-start age in the matched smoke; Low
latency recorded resumed-stream starvation. Balanced/profile 1 is now the production default; baseline/profile 0 remains
available as an explicit compile-time override.

Microphone input is described in [Microphone passthrough](#microphone-passthrough).
Ordinary stereo/5.1/7.1 Opus output is unchanged.

## Controller speaker

Vibepollo 2.0.2 and later forward the composite DualSense endpoint's speaker
channels 1/2 as encrypted control packet `0x5602` (48 kHz S16LE stereo, 240 frames).
Games that talk through the controller, such as radio calls, use this output.
ProsperoLight opens AudioOut's pad speaker port (type 4, index 0, 256-frame grains,
48 kHz, S16 mono) per controller and mixes the two channels to mono.

- The connection advertises session feature `0x08` only when a speaker port opened
  during the 50ms startup preflight. Each controller then advertises
  `LI_CCAP_PS_SPEAKER_PCM` (`0x4000`, PlayStation type only) and sends a 20-byte
  owner binding (`0x55000009`) immediately before its arrival. Every allocation gets
  a new nonzero owner; packets carrying another owner are rejected.
- A per-controller jitter buffer primes 40ms, fills gaps up to 20ms with silence,
  re-primes after longer gaps, restarts on a new generation or discontinuity flag
  and trims back to 40ms whenever more than 100ms is queued. There is no resampling.
- Settings → Controller → **Controller speaker volume** (0–200%, default 100%, saved in
  `prosperolight-speaker.bin`) scales the mono mix as blocks arrive; above 100% the
  samples saturate at the 16-bit limits instead of wrapping.
- An output failure closes the port and retries every second, withdrawing readiness
  meanwhile. Counters are logged as `DualSense speaker` rows at the diagnostic cadence.

References: [Vibepollo controller speaker contract](https://github.com/Nonary/Vibepollo/blob/master/docs/controller_speaker_pcm.md),
[Nonary/moonlight-common-c PR #2](https://github.com/Nonary/moonlight-common-c/pull/2).

## Microphone passthrough

Settings → Audio → **Microphone passthrough** (off by default) sends the player's
microphone to the PC, where the host plays it on its virtual DualSense's microphone
(USB endpoint `0x82`), as with a DualSense plugged into the PC. It needs a host with
Vibepollo's controller microphone support
([Nonary/Vibepollo PR #783](https://github.com/Nonary/Vibepollo/pull/783), not merged
yet) and the `usbip_ds5` virtual DualSense, the same path as the controller speaker.

- Capture uses AudioIn for the signed-in player (`sceAudioInOpen(user, 1, 0, 256,
  16000, 0)`: purpose "general", 256-frame blocks, 16 kHz S16 mono) on its own thread,
  started once the connection is up. AudioIn follows the console's selected input
  device: the controller's microphone, or a headset on the controller's jack or
  connected to the console. One device is captured at a time; nothing is mixed.
- Blocks are gathered into 20 ms frames, scaled by **Microphone volume** (0–200%,
  default 100%; above the knee at 75% of full scale a soft limiter bends peaks
  instead of clipping) and encoded as Opus VOIP at 32 kbps.
- Each frame goes out as control packet `0x5603` (version 1, codec 1 Opus 48 kHz
  mono, `sampleCount` 960 in 48 kHz samples), unsequenced on the controller's gamepad
  channel of the encrypted control stream. The session advertises feature `0x20` in
  `x-ml-general.featureFlags` only when the setting is on.
- The stream menu's Settings have **Microphone** (Off / On / Muted) and **Microphone
  volume**. Muted closes the input and sends the DualSense audio status packet
  (`0x5500000A`) with the mute flag; the host then plays silence. A mute lasts one
  stream. Off and On are saved; turning it on during a stream that started without it
  applies from the next stream, because the host learns of it at connection time.
- An input failure closes AudioIn and retries every second. The settings are saved in
  `prosperolight-microphone.bin`, and the stream's counters are logged as one
  `Microphone passthrough result` row when it ends.

PS5 party voice chat is not involved and is out of scope. References:
[Nonary/moonlight-common-c PR #5](https://github.com/Nonary/moonlight-common-c/pull/5)
(the client side, carried as `patches/moonlight-common-c/0006-vibepollo-controller-mic.patch`).

## Battery

An app process cannot read the DualSense battery: the `/dev/hid` request that
returns it fails with `EPERM`, and the public pad API has no battery field. The
package carries [ps5-hid-service](https://github.com/BlackBearRevived/ps5-hid-service)
(pinned in `deps.json`, built by `tools/build-hid-service.py`), a payload that reads
it and answers `GET /api/v1/devices/<id>` on `127.0.0.1:9330`.

- With Settings → Controller → **Send battery to PC** on (`prosperolight-battery.bin`,
  default on), the stream sends `/app0/ps5-hid-service.elf` to the payload loader on
  `127.0.0.1:9021` at start. A helper already running keeps its port and the new copy
  exits; the helper exits on its own a minute after the last request.
- Each pad's HID device id comes from `scePadGetDeviceId` on connection. A worker
  thread asks for every tracked id at once when a pad connects and then every 30
  seconds, retrying each second for 10 seconds after sending the helper. A 404
  `no_such_device` makes the pad read its id again; an unreachable helper is sent
  again at most once a minute.
- Helper state 0 is `LI_BATTERY_STATE_DISCHARGING`, 1 `CHARGING`, 2 `FULL`; the level
  is capped at 100. A pad without a battery reading reports `UNKNOWN`.
- Fail-safe: if the helper cannot be sent, is still unreachable after the 10-second
  start, or gives three invalid replies in a row, every pad goes back to `UNKNOWN`
  (sent as a change) and `battery_helper_state` becomes `Failed`. Settings then grays
  **Send battery to PC** out with "Battery helper not working". The worker keeps
  sending the helper at most once a minute; a valid answer sets `Working` again. Each
  stream with the setting on starts from `NotTried`.
- `LiSendControllerBatteryEvent` is sent once after each arrival and then only when
  the report changes. `LI_CCAP_BATTERY_STATE` is advertised in the arrival only when
  a helper reading already exists; the arrival is never delayed for one.

## Native API provenance and licensing

The new renderer/probe are original code using public ABI descriptions, not copied
emulator DSP or HID implementations. SDK imports already include Open/Output/Close/
GetPortState; no proprietary headers, kernel modifications or extra import stubs.

- [SharpProspero AudioOut ABI](https://github.com/SvenGDK/SharpProspero/blob/main/src/SharpProspero/Interop/Audio/AudioOut.cs)
- [Porpoise speaker (case-sensitive Main branch)](https://github.com/elripalda/Porpoise-Dolphin-Emulator-for-PS5/blob/Main/src/porpoise_speaker.cpp)
- [Kyty audio reference](https://github.com/KytyPS5/KytyPS5/blob/9e41d8320a2774b303fbad344c2347e8d0292e83/src/libs/audio.cpp)
- [Kyty haptics reference](https://github.com/KytyPS5/KytyPS5/blob/9e41d8320a2774b303fbad344c2347e8d0292e83/src/libs/dualSenseHaptics.cpp)
- [Vibepollo 2.0.1 waveform contract](https://github.com/Nonary/Vibepollo/blob/2.0.1/docs/windows-dualsense-haptics.md)

## Protocol provenance

The moonlight-common-c revision is upstream `94c65fd`. A small, repeatable
haptics-only extension, `patches/moonlight-common-c/0003-vibepollo-haptics.patch`,
is applied by `tools/deps.py` when the source is fetched, after the codec patches
it composes with; the pinned upstream commit is unchanged.

- [Moonlight controller APIs](https://github.com/moonlight-stream/moonlight-common-c/blob/master/src/Limelight.h)
- [Nonary haptics wire contract at 927eba9](https://github.com/Nonary/moonlight-common-c/blob/927eba9639f3c9b5037ab45fc0d6486e2a19b39f/src/ControllerHaptics.h)
- [DualSense HID trigger packet encodings](https://gist.github.com/Nielk1/6d54cc2c00d2201ccb8c2720ad7538db/f73a299fdc52f43be84d39e62734192ad82bb393)
- [Public duaLib pad and trigger ABI](https://github.com/WujekFoliarz/duaLib/blob/03bad1bea2a36561b520846776f2a07ced6773e0/src/include/duaLib.h)
- [OpenOrbis public pad APIs](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/include/orbis/Pad.h)

The haptic wire header retains its original GPL-3.0-or-later notice. The trigger
payload decoder and platform glue are newly written; duaLib is a reference,
not a linked dependency. No PC HID driver or third-party native code is bundled.

## Hardware review

Historical per-feature observations below describe the older controller implementation.
For the new waveform path, see the [dated validation report](DUALSENSE_WAVEFORM.md); compile/API success alone
does not establish physical effect fidelity.

1. Start a stream with one DualSense. Check every button, both sticks and analog
   triggers; verify that Touchpad + L3 sends Back and Touchpad + R3 sends Guide to
   the host. The Create and PS buttons still open the console's own menus.
2. Enable the host's PlayStation/DualSense virtual controller support. In a game
   that outputs effects, check rumble, left/right adaptive resistance and LEDs.
   Search `logs/debug-trace.txt` for `DualSense approximated` and `DualSense unsupported`.
   Each line records the slot, side, raw mode and ten payload bytes in wire order,
   plus the selected native mode or the rejection reason. Each type can produce one
   line of each kind per side per connection. When reporting an effect, include both
   the line and what the trigger felt like during the specific game action.
   If there is no rejection line, check the periodic `triggers=` count and any native
   `adaptive triggers failed` messages to see how far the request got.
3. Use a host controller diagnostic or Steam Input that requests sensors. Check
   gyro direction and accelerometer data. Rates should become nonzero in logs;
   stopping sensor use should return them to zero.
4. Check touchpad taps/drags, two fingers and lift/re-touch. Verify local
   touchpad shortcuts still open keyboard, toggle mouse/HUD and exit the stream.
5. Assign a second pad to a different PS5 user/guest and check that a local
   multiplayer game sees two separate players. Repeat with three/four pads.
6. Connect another assigned pad during streaming, disconnect/reconnect it and
   log its user out. Other players must retain their numbering and input.
7. Open/close the PS5 menu during an effect, then resume. Exit streaming during
   trigger resistance: vibration and resistance must stop, LEDs reset.
8. Switch PyroWave → HEVC → PyroWave and repeat with two controllers. Reconnect
   to the host without restarting the client; no stale feedback should replay.
9. Check a native-haptics game separately. `DualSense waveform` RX/ready counters
   must increase; separately confirm physical left/right waveform effects. API
   acceptance and counters alone are insufficient for waveform-fidelity acceptance.

## Review fixes

Touchpad + L3 sends the host's Back button; Touchpad + R3 sends Guide. Both work for all controller slots and suppress constituent button clicks and touch contacts while held. PS/Create remain system-owned. DualSense connections explicitly select scePad rumble mode (2) for legacy vibration. Nonzero low amplitudes are preserved when converting 16-bit host motor values.

On Windows Vibepollo can emulate DualSense with `gamepad = vhf_ds5`, provided its virtual gamepad driver is installed. `ds4` uses a PS4 device. Reference: https://github.com/Nonary/Vibepollo/blob/master/docs/configuration.md .

## Local pre-PR validation (2026-10-02)

The upstream workflow commands were run in the Linux build container using
Clang 18 and Python 3.13 with its pinned Mbed TLS code-generation dependencies:

- `make lint`: formatting, Clang static analysis, attribution, metadata and shell checks.
- `make test-unit test-performance-guards`: 42 GoogleTest cases, C++ allocation
  runtime, pipeline lifetime, socket handling and mocked thread-placement checks.
- `make test-integration`: 49 host tooling tests.
- `make test-stream-performance`: scalar/SIMD FEC recovery and matching parity,
  five upstream Opus tests per variant, and stereo/six-channel PCM comparison.
- `make libc` and `sha256sum -c libc.prx.sha256`: deterministic runtime rebuild
  and matching checked-in checksum.
- `make ffpfsc FEC_SIMD=1 OPUS_SIMD=1 PERFORMANCE_DETAIL=1 FLIP_POLL_US=200
  INPUT_POLL_US=2000 VIDEO_SLICES_PER_FRAME=8`: independent release build,
  valid FSELF integrity and verified FFPFSC packaging with zero warnings/errors.

These host checks do not prove controller output on PS5. User review separately
confirmed two controllers, rumble, touchpad, RGB, acceleration, gyroscope and
adaptive triggers in the combined PyroWave preview. Three/four-controller use
and the new Back/Guide shortcuts have not yet been confirmed by user review.
