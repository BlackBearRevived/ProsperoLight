# moonlight-common-c patches

Applied in order to upstream moonlight-common-c at the commit `deps.json` pins.

- `0001-vibepollo-independent-record-protocol.patch`: PyroWave's independent-frame
  negotiation, depacketization, record-start and lost-packet markers, critical-packet
  metadata and partial-frame timeout and recovery. Derived from Nonary's
  moonlight-common-c revisions `927eba9639f3c9b5037ab45fc0d6486e2a19b39f` and
  `3bbe8e818b42a8a1dc3a1381149b7e818fbd33fd`, without their haptics and keyboard
  changes; upstream H.264/HEVC IDR-drop behaviour is kept. See docs/PYROWAVE.md.
- `0002-video-delivery-counters.patch`: a callback for every video datagram received
  (`notifyVideoDatagramReceived`), which the stream statistics count.
- `0003-vibepollo-haptics.patch`: the DualSense haptics control packet
  (`ControllerHaptics.h`), following Nonary's wire contract at `927eba9`. See
  docs/DUALSENSE.md.
- `0004-vibepollo-controller-speaker.patch`: the DualSense speaker extension
  (`ControllerSpeakerPcm.h`, control packet `0x5602`, an owner binding before the
  controller arrival and `LiStartConnectionWithSpeakerPcm`), following
  Nonary/moonlight-common-c PR #2. See docs/DUALSENSE.md.
- `0005-pyrowave-link-speed.patch`: `STREAM_CONFIGURATION.pyrowaveLinkMbps`, sent as
  Vibepollo's `x-ss-video[0].pyrowaveLinkMbps` ANNOUNCE attribute when nonzero, so the
  host paces PyroWave to the slower of its own link and the client's (Vibepollo
  `docs/pyrowave-protocol.md`). See docs/PYROWAVE.md.
- `0006-vibepollo-controller-mic.patch`: controller microphone audio
  (`ControllerMic.h`, control packet `0x5603`, session feature `0x20`,
  `LiSetControllerMicEnabled` and `LiSendControllerMicAudio`) and the DualSense audio
  status input packet (`ControllerDualSenseAudio.h`, `0x5500000A`,
  `LiSendDualSenseAudioStatusEvent`), the microphone part of Nonary/moonlight-common-c
  PR #5 without its extended output callbacks. See docs/DUALSENSE.md.
- `0007-apollo-server-commands.patch`: `LiSendExecServerCmd`, which asks an Apollo or
  Vibepollo host to run one of its server commands: control packet `0x3000` with the
  command's index in the host's `/serverinfo` `<ServerCommand>` list as the first byte
  of a 4-byte payload, sent reliably on control channel `0x08`, as Apollo's own
  moonlight-common-c does. The host sends no result. See docs/USER_GUIDE.md.
- `0008-audio-queue-bound.patch`: raises the audio packet queue from 30 to 100 packets.
  An overflow discards the whole queue, and packets held up by a Wi-Fi stall arrive all
  at once. `include/audio_buffer.hpp` limits the latency instead. See #68.
- `0009-loss-recovery.patch`: ProsperoLight's own. A reference-frame invalidation the
  host does not answer within 300 ms becomes a keyframe request (upstream waits for 120
  dropped frames); with `CAPABILITY_INTRA_REFRESH` decoding continues after a loss
  instead of waiting for a keyframe; and `LiSetVideoLossTest`, which discards received
  packets for tests. See docs/design/LOSS_RECOVERY.md.
- `0010-pyrowave-receive-ring.patch`: ProsperoLight's own. PyroWave packets are received
  on a thread that only empties the socket, into buffers allocated once per stream
  (`VideoPacketRing.c`), and assembled on a second thread, `VideoAssemble`. A frame's
  receive time is now when its first packet left the socket.
  `LiGetVideoReceiveStats` reports the ring's use. See docs/PYROWAVE.md and #248.
- `0011-pyrowave-lost-tail.patch`: a PyroWave frame whose last packets are lost is
  delivered after 3 ms of silence, or when it is due but at least 1.2 ms after the last
  packet, instead of when the next frame starts. From Nonary's revision
  `9348def91b5bbe9f21ba5af4aa11fcadc85b5875`, without its pace announcement;
  `RTP_VIDEO_STATS.frameCountTailLost` and the PyroWave case of `LiSetVideoLossTest` are
  ProsperoLight's own. See docs/PYROWAVE.md and #249.
- `0012-capture-timing.patch`: the capture time of each frame and the probes that match
  the PC's clock to the console's (`CaptureClock.h`, control packets `0x5510` and `0x5511`,
  `x-ss-video.captureTiming`, `DECODE_UNIT.captureStartHostUs` and
  `LiGetCaptureClockEstimate`), only when the host offers version 1. Derived from Nonary's
  moonlight-common-c (`e33c4d0`, `0577df8` and `f0de13c`), with a slower, constant probe rate. See
  docs/PERFORMANCE_GUIDE.md and #254.
- `0013-video-reorder.patch`: on a link that has delivered video packets out of order in
  the last five minutes, H.264/HEVC packets of later frames wait up to 40 ms for the late
  packets of an incomplete frame (`RtpvAddUnorderedPacket`). On other links a loss is
  reported at once, as upstream does. `RTP_VIDEO_STATS.frameCountReorderSaved` and
  `frameCountReorderExpired` count the results. Reworked from LedyBacer's reorder window
  in ProsperoLight PR #70.
- `0014-audio-fec-wait.patch`: on such a link, an incomplete audio FEC block waits for its
  own length plus 10 ms (30 ms with 5 ms packets). Upstream adds milliseconds to
  microseconds and waits only 10 ms. From LedyBacer's PR #70.

These were applied by `tools/pyrowave/apply-transport.sh` and
`tools/controllers/apply-haptics.sh` before the patches moved here; the result is the
same tree.
