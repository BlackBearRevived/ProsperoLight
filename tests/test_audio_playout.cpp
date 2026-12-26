/* ps5-native-app-boilerplate - Stream audio output thread regressions.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define PROSPEROLIGHT_LAN_TELEMETRY 0
#define PROSPEROLIGHT_PERFORMANCE_DETAIL 1
#include "../src/moonlight_stream.cpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do                                                                                             \
    {                                                                                              \
        if (!(condition))                                                                          \
        {                                                                                          \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace
{
std::atomic<unsigned> outputs{}, loud_outputs{};
std::atomic<int> output_result{}, open_result{1}, closes{}, drains{};
int decoder_storage;
} // namespace

extern "C"
{
    int sceKernelUsleep(uint32_t microseconds)
    {
        return usleep(microseconds);
    }
    int32_t sceAudioOutInit(void)
    {
        return 0;
    }
    int32_t sceAudioOutOpen(int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t)
    {
        return open_result;
    }
    int32_t sceAudioOutClose(int32_t)
    {
        ++closes;
        return 0;
    }
    int32_t sceAudioOutOutput(int32_t, const void *pcm)
    {
        if (!pcm)
        {
            ++drains;
            return 0;
        }
        // Eight channels of 7.1: the last sample of the last channel.
        if (static_cast<const int16_t *>(pcm)[AUDIO_GRAIN_FRAMES * 8 - 1] != 0)
            ++loud_outputs;
        ++outputs;
        if (output_result < 0)
            return output_result;
        usleep(1000); // hardware pacing, faster than real time
        return 0;
    }
    OpusMSDecoder *opus_multistream_decoder_create(opus_int32, int, int, int, const unsigned char *,
                                                   int *error)
    {
        *error = 0;
        return reinterpret_cast<OpusMSDecoder *>(&decoder_storage);
    }
    void opus_multistream_decoder_destroy(OpusMSDecoder *)
    {
    }
    int opus_packet_get_nb_samples(const unsigned char *, opus_int32, opus_int32)
    {
        return 240;
    }
    int opus_multistream_decode(OpusMSDecoder *, const unsigned char *, opus_int32, opus_int16 *pcm,
                                int, int)
    {
        std::fill(pcm, pcm + 240 * 8, int16_t(1000));
        return 240;
    }
    int LiGetPendingAudioDuration(void)
    {
        return 0;
    }
    void LiGetRTPAudioStats(PRTP_AUDIO_STATS)
    {
    }
}
int lan_http_report_text(const char *)
{
    return 0;
}

int main()
{
    OPUS_MULTISTREAM_CONFIGURATION opus{};
    opus.sampleRate = 48000;
    opus.channelCount = 8;
    opus.streams = 5;
    opus.coupledStreams = 3;
    opus.samplesPerFrame = 240;
    char packet[8]{};

    // A reconnect opens and closes the stream's audio again in the same process.
    for (unsigned session = 1; session <= 3; ++session)
    {
        outputs = loud_outputs = 0;
        CHECK(ps5_audio_init(AUDIO_CONFIGURATION_71_SURROUND, &opus, nullptr, 0) == 0);
        const uint64_t started = monotonic_us();
        for (unsigned i = 0; i < 90; ++i) // 450 ms at once, as after a stall
            ps5_audio_sample(packet, sizeof(packet));
        CHECK(monotonic_us() - started < 200000); // decoding never waits for AudioOut
        while (loud_outputs < 4 && monotonic_us() - started < 5000000)
            usleep(1000);
        while (audio_state.packets && outputs < 200 && monotonic_us() - started < 5000000)
            usleep(1000);
        CHECK(loud_outputs >= 4);
        CHECK(outputs >= 200); // it keeps running once the audio ran out
        ps5_audio_cleanup();
        CHECK(closes == int(session) && drains == int(session));
        CHECK(audio_state.packets == 90 && audio_state.output_errors == 0);
        CHECK(audio_playout.buffer.stats().underruns == 1);
        CHECK(audio_playout.buffer.stats().trims >= 1);
        const unsigned after = outputs;
        usleep(20000);
        CHECK(outputs == after);
        ps5_audio_cleanup(); // harmless twice
    }

    // A failing port must not turn the thread into a busy loop.
    outputs = 0;
    output_result = -1;
    CHECK(ps5_audio_init(AUDIO_CONFIGURATION_71_SURROUND, &opus, nullptr, 0) == 0);
    usleep(100000);
    ps5_audio_cleanup();
    CHECK(outputs > 0 && outputs < 40);
    CHECK(audio_state.output_errors == outputs);

    // Without a port there is no thread.
    open_result = -1;
    CHECK(ps5_audio_init(AUDIO_CONFIGURATION_71_SURROUND, &opus, nullptr, 0) == -1);
    CHECK(!audio_playout.started);
    std::puts("Audio playout thread checks PASS");
}
