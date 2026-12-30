# Decoder overload recovery for H.264 and HEVC

Issue: [#247](https://github.com/BlackBearRevived/ProsperoLight/issues/247).
**Status: on by default. Tested on a console with H.264 at 60 and 120 FPS and HEVC at 60 FPS.**

Received frames wait in moonlight-common-c's queue, which holds 15, until the decode
thread takes them. `include/decoder_overload.hpp` limits how long they may wait.

| Rule | Value |
| --- | --- |
| A frame has waited too long after | 80 ms, with at least two more behind it |
| Recover when the queue is longer than when that began | after 100 ms |
| Recover when it has not cleared | after 250 ms |
| Time between recoveries | at least 2 s |
| Recoveries until decoding has kept up for 30 s | 3, then the message, once |

- **Recovery** discards the queue and asks for a keyframe, exactly as after a network
  loss. The decoder has not seen the discarded frames, so it is not reset.
- **Network stalls:** frames that arrive together also wait for each other, but the
  queue clears well within 250 ms and does not grow, so nothing is discarded.
- **A full queue:** moonlight-common-c discards it and asks for a keyframe by itself.
  At 120 FPS a strong overload can get there first. It counts as one of the three.
- **After the third**, only that full-queue rule is left. A stream that is always too
  heavy still hitches then: the PS5 cannot decode it in time, so frames have to go.
- **Automatic bitrate** lowers the bitrate in the second after a recovery or a full
  queue, instead of waiting for three slow seconds.

It replaces two older rules. `CATCHUP_QUEUE_FRAMES` was off by default. The one
"latency resync" per stream asked for a keyframe but still decoded the whole queue, so
it did not shorten the delay.

**Skipping frames without a keyframe** is not done. It needs frames that no other frame
refers to. Low-latency streams normally use every frame as the reference for the next
one. This has not been checked on captured streams.

## Build options

| Variable | Default | Meaning |
| --- | --- | --- |
| `DECODER_MAX_QUEUE_MS` | 80 | The limit, 40-500 ms. `0` turns the recovery and its message off. |
| `DECODER_STALL_TEST` | 0 | Developer only. `1` makes 16 frames every 20 s take two frame times; `2` makes every frame take 1.25. |

## Testing on a console

Build with `PERFORMANCE_DETAIL=1` and the release build's other options, and turn on
diagnostic logs. Use H.264 and HEVC at 60 and 120 FPS.

1. `DECODER_STALL_TEST=1` for two minutes: a short hitch at most every 20 s, normal
   latency after it. The message appears once, at the fourth burst or earlier: 20 s
   between bursts is less than the 30 s that give the three recoveries back.
2. `DECODER_STALL_TEST=1 DECODER_MAX_QUEUE_MS=0`: the same bursts without recovery.
3. `DECODER_STALL_TEST=2`: the message appears once.
4. Neither option, on Wi-Fi: `recoveries_growing` and `recoveries_sustained` stay 0.

`decoder_overload` in the performance summary holds the result:

| Field | Meaning |
| --- | --- |
| `recoveries_growing`, `recoveries_sustained` | Recoveries, by the rule that caused them. |
| `queue_overflows` | Full queues that moonlight-common-c discarded. |
| `suppressed` | Recoveries not made because three were used up. |
| `overloaded` | The message was shown and decoding has not kept up for 30 s since. |
| `queue_age_max_us` | The longest wait of a frame. |
| `recovered`, `recovery_mean_us`, `recovery_max_us` | Time from discarding the queue to the first frame that waited less than 40 ms. |

In the PC simulation (60 ms from the request to the keyframe) a 120 FPS stream is back
to normal within 100 ms of the recovery.

### Results

Wired 4K streams on a PS5, 2026-12-29, 80-100 Mbps, no packet loss or decode errors.
The first three used `DECODER_STALL_TEST=1`, the last one the release build's options.

| Stream | Recoveries | Full queues | Longest wait | Time to recover (mean) |
| --- | ---: | ---: | ---: | ---: |
| H.264, 60 FPS | 3 | 2 | 238 ms | 34 ms |
| HEVC, 60 FPS | 3 | 3 | 238 ms | 34 ms |
| H.264, 120 FPS | 3 | 5 | 126 ms | 22 ms |
| HEVC, 120 FPS, no test bursts | 0 | 0 | 1 ms | - |

- After every burst the queue was empty again within about two seconds.
- In the H.264 stream at 120 FPS two of the recoveries were real: frames of about 75 KB
  took 15.5 ms each to decode while a new one arrived every 9 ms.
- In the HEVC stream at 120 FPS the PC sent about 100-109 FPS.
- Not tested: bursts with HEVC at 120 FPS, tests 2 and 3, and Wi-Fi.
