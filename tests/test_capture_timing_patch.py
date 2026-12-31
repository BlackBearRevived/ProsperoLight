# ps5-native-app-boilerplate - Capture times and the PC's clock.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""moonlight-common-c patch 0012: clock probes, the offer and the longer frame header."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT / 'third_party/moonlight-common-c'

# A PC whose clock starts elsewhere, drifts, steps and sleeps, over a network whose
# two directions differ. Every estimate must hold the true offset within its bound.
CLOCK = r"""
#include "CaptureClock.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>

static CAPTURE_CLOCK_TRACKER tracker;
static uint64_t now_us;
static double host_us, rate;

static void pass(uint64_t us) { now_us += us; host_us += us * rate; }

static bool probe(uint64_t up_us, uint64_t host_time_us, uint64_t down_us) {
    uint64_t sent = now_us, received, answered;
    assert(captureClockBeginProbe(&tracker, sent));
    pass(up_us);
    received = (uint64_t)host_us;
    pass(host_time_us);
    answered = (uint64_t)host_us;
    pass(down_us);
    return captureClockAccept(&tracker, sent, received, answered, now_us);
}

static bool known(LI_CAPTURE_CLOCK_ESTIMATE* estimate) {
    return captureClockSelect(&tracker, now_us, (uint64_t)host_us, estimate);
}

static void check(uint64_t largest_error_us) {
    LI_CAPTURE_CLOCK_ESTIMATE e;
    int64_t error;
    assert(known(&e));
    error = (int64_t)host_us + e.offsetUs - (int64_t)now_us;
    assert(llabs(error) <= (int64_t)e.uncertaintyUs + 1);
    assert(e.uncertaintyUs <= largest_error_us);
}

static void start(double host, double drift_ppm) {
    memset(&tracker, 0, sizeof(tracker));
    now_us = 5000000;
    host_us = host;
    rate = 1 + drift_ppm / 1e6;
}

int main(void) {
    LI_CAPTURE_CLOCK_ESTIMATE e;

    // Drift in both directions, for ten minutes, with jitter on either path
    for (int drift = -400; drift <= 400; drift += 200) {
        start(drift < 0 ? 9e11 : 1000, drift);
        assert(!known(&e));
        srand(1);
        for (int i = 0; i < 1000; ++i) {
            assert(probe(300 + rand() % 3000, rand() % 200, 300 + rand() % 3000));
            check(4000);
            pass(CAPTURE_CLOCK_PERIOD_US);
            check(4000);
        }
        assert(tracker.generation == 0);
    }

    // All of the delay in one direction is the worst case, and stays inside the bound
    start(1e9, 0);
    assert(probe(8000, 0, 0)); check(4100);
    start(1e9, 0);
    assert(probe(0, 0, 8000)); check(4100);

    // A quiet probe is kept while later ones are slow
    start(1e9, 100);
    assert(probe(200, 0, 200)); pass(CAPTURE_CLOCK_PERIOD_US);
    assert(probe(9000, 0, 2000)); check(1000);

    // One probe at a time, and at most one per period
    start(1e9, 0);
    assert(captureClockBeginProbe(&tracker, now_us));
    assert(!captureClockBeginProbe(&tracker, now_us + CAPTURE_CLOCK_PERIOD_US));
    assert(captureClockBeginProbe(&tracker, now_us + CAPTURE_CLOCK_REPLY_TIMEOUT_US));
    // The first one's reply comes too late, and others make no sense
    now_us += CAPTURE_CLOCK_REPLY_TIMEOUT_US;
    assert(!captureClockAccept(&tracker, 5000000, 100, 100, now_us + 10));
    assert(!captureClockAccept(&tracker, now_us, 0, 100, now_us + 10));
    assert(!captureClockAccept(&tracker, now_us, 200, 100, now_us + 10));
    assert(!captureClockAccept(&tracker, now_us, 100, 200, now_us + 10));
    assert(!captureClockAccept(&tracker, now_us, 100, 100, now_us - 1));
    assert(!known(&e));
    assert(captureClockAccept(&tracker, now_us, 100, 105, now_us + 10));
    assert(!captureClockAccept(&tracker, now_us, 100, 105, now_us + 10)); // Twice

    // Replies stop: the estimate goes away instead of growing old
    start(1e9, 0);
    assert(probe(500, 0, 500));
    pass(CAPTURE_CLOCK_WINDOW_US - 1); check(3000);
    pass(1);
    assert(!known(&e));

    // The PC sleeps. Its clock may stand still or go on; the console's goes on
    for (int stands_still = 0; stands_still < 2; ++stands_still) {
        start(1e9, 0);
        for (int i = 0; i < 4; ++i) { assert(probe(500, 0, 500)); pass(CAPTURE_CLOCK_PERIOD_US); }
        now_us += 3600000000u;
        if (!stands_still) host_us += 3600000000u;
        assert(!known(&e));
        assert(probe(500, 0, 500));
        check(600);
        assert(captureClockSelect(&tracker, now_us, (uint64_t)host_us, &e) && e.generation == 1);
        pass(CAPTURE_CLOCK_PERIOD_US);
        assert(probe(500, 0, 500));
        check(600);
    }

    // A clock that steps between two probes: nothing until another probe agrees
    for (int step = -40000; step <= 40000; step += 80000) {
        start(1e9, 0);
        for (int i = 0; i < 4; ++i) { assert(probe(500, 0, 500)); pass(CAPTURE_CLOCK_PERIOD_US); }
        host_us += step;
        assert(probe(500, 0, 500));
        assert(!known(&e));
        pass(CAPTURE_CLOCK_PERIOD_US);
        assert(probe(500, 0, 500));
        check(600);
        assert(known(&e) && e.generation == 1);
    }

    // A new connection starts from nothing, also to a PC that restarted
    start(77, 0);
    assert(!known(&e));
    assert(probe(500, 0, 500));
    check(600);

    // A capture time from another epoch has no estimate
    assert(!captureClockSelect(&tracker, now_us, (uint64_t)host_us + 60000000, &e));
    return 0;
}
"""

OFFER = r"""
#include "RtspConnection.c"
#undef NDEBUG
#include <assert.h>
int AppVersionQuad[4] = {7, 1, 431, -1};
static bool offered(const char* payload) { return isCaptureTimingOffered(payload); }
int main(void) {
    assert(offered("v=0\r\na=x-ss-video.captureTiming:1\r\na=x\r\n"));
    assert(offered("a=x-ss-video.captureTiming:1\n"));
    assert(offered("a=x-ss-video.captureTiming:1"));
    assert(!offered("v=0\r\na=x-ss-general.featureFlags:3\r\n"));
    assert(!offered("a=x-ss-video.captureTiming:0\n"));
    assert(!offered("a=x-ss-video.captureTiming:2\n"));
    assert(!offered("a=x-ss-video.captureTiming:12\n"));
    AppVersionQuad[3] = 0; // GeForce Experience
    assert(!offered("a=x-ss-video.captureTiming:1\n"));
    AppVersionQuad[3] = -1;
    AppVersionQuad[2] = 415; // No encrypted control stream
    assert(!offered("a=x-ss-video.captureTiming:1\n"));
    return 0;
}
"""

# One-packet PyroWave frames through the real depacketizer.
FRAME = r"""
#include "VideoDepacketizer.c"
#undef NDEBUG
#include <assert.h>
int NegotiatedVideoFormat = VIDEO_FORMAT_PYROWAVE, AppVersionQuad[4] = {7, 1, 431, -1};
uint32_t SunshineFeatureFlags;
bool CaptureTimingEnabled;
STREAM_CONFIGURATION StreamConfig;
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;
DECODER_RENDERER_CALLBACKS VideoCallbacks;
bool isReferenceFrameInvalidationEnabled(void) { return false; }
void connectionReceivedCompleteFrame(uint32_t frame, bool ltr) {}
void connectionDetectedFrameLoss(uint32_t start, uint32_t end) {}
void notifyKeyFrameReceived(void) {}
void LiRequestIdrFrame(void) {}
bool LiGetCurrentHostDisplayHdrMode(void) { return false; }

static uint64_t captured;
static int units, length;
static unsigned latency;
static char first;
static int submit(PDECODE_UNIT unit) {
    ++units;
    captured = unit->captureStartHostUs;
    latency = unit->frameHostProcessingLatency;
    length = unit->fullLength;
    first = unit->bufferList->data[0];
    return DR_OK;
}

static void frame(int number, int header, int payload) {
    int size = sizeof(RTP_PACKET) + 4 + sizeof(NV_VIDEO_PACKET) + header + payload;
    char* data = calloc(1, size + sizeof(RTPV_QUEUE_ENTRY));
    PRTPV_QUEUE_ENTRY entry = (PRTPV_QUEUE_ENTRY)(data + size);
    PRTP_PACKET rtp = (PRTP_PACKET)data;
    PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)(data + sizeof(*rtp) + 4);
    unsigned char* body = (unsigned char*)(video + 1);
    rtp->header = 0x80 | FLAG_EXTENSION;
    video->frameIndex = LE32(number);
    video->streamPacketIndex = LE32(number << 8);
    video->flags = FLAG_CONTAINS_PIC_DATA | FLAG_SOF | FLAG_EOF;
    video->fecInfo = LE32(1u << 22);
    video->multiFecFlags = 0x10;
    body[0] = 1;
    body[1] = 42;
    body[3] = 2;
    body[4] = (unsigned char)(header + payload);
    if (header == 16) for (int i = 0; i < 8; ++i) body[8 + i] = 8 - i; // Little-endian
    memset(body + header, 0x5A, payload);
    entry->packet = rtp;
    entry->length = size;
    entry->receiveTimeUs = 1000;
    queueRtpPacket(entry);
}

int main(void) {
    VideoCallbacks.capabilities = CAPABILITY_DIRECT_SUBMIT;
    VideoCallbacks.submitDecodeUnit = submit;
    initializeVideoDepacketizer(1392);

    // An older PC: eight bytes, and no capture time
    frame(1, 8, 32);
    assert(units == 1 && captured == 0 && latency == 42 && length == 32 && first == 0x5A);
    CaptureTimingEnabled = true;
    frame(2, 16, 32);
    assert(units == 2 && captured == 0x0102030405060708 && latency == 42 && length == 32 && first == 0x5A);
    CaptureTimingEnabled = false;
    frame(3, 8, 32);
    assert(units == 3 && captured == 0 && length == 32);
    return 0;
}
"""


@unittest.skipUnless(sys.platform.startswith('linux'), 'ELF section-GC harness uses the Linux builder')
class CaptureTimingPatchTests(unittest.TestCase):
    def run_c(self, code, *sources):
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)
            (p / 'test.c').write_text(code)
            subprocess.run([os.environ.get('HOST_CC', 'clang'), '-std=gnu11', '-O1', '-g', '-w',
                            '-DUSE_MBEDTLS', '-DHAS_SOCKLEN_T', '-ffunction-sections', '-fdata-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I' + str(COMMON / 'src'), '-I' + str(COMMON / 'enet/include'),
                            '-I' + str(COMMON / 'nanors'), '-I' + str(COMMON / 'nanors/deps'),
                            '-I' + str(COMMON / 'nanors/deps/obl'),
                            '-I' + str(ROOT / 'third_party/mbedtls/include'), str(p / 'test.c'),
                            *(str(COMMON / 'src' / name) for name in sources),
                            '-pthread', '-Wl,--gc-sections', '-o', str(p / 'check')], check=True)
            subprocess.run([str(p / 'check')], check=True, timeout=60)

    def test_clock_estimates_hold_through_drift_steps_sleep_and_reconnects(self):
        self.run_c(CLOCK)

    def test_only_version_1_of_a_sunshine_host_is_accepted(self):
        self.run_c(OFFER)

    def test_the_capture_time_is_read_from_the_longer_frame_header(self):
        self.run_c(FRAME, 'ByteBuffer.c', 'LinkedBlockingQueue.c', 'Platform.c', 'VideoPacketRing.c')


if __name__ == '__main__':
    unittest.main()
