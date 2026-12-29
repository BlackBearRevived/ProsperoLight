# Decoder overload recovery for H.264 and HEVC

Issue: [#247](https://github.com/BlackBearRevived/ProsperoLight/issues/247).
**Status: on by default, tested on the PC only. Not yet measured on a console.**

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
   latency after it. The message must not appear at 60 FPS.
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
