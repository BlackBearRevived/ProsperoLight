# ps5-native-app-boilerplate - Loss recovery in the patched moonlight-common-c.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT / 'third_party/moonlight-common-c'

# The real depacketizer and its real queue, fed whole frames on a fake clock.
DEPACKETIZER = r"""
#include "Limelight-internal.h"
static uint64_t now_us = 1000000;
static uint64_t test_clock(void) { return now_us; }
#define PltGetMicroseconds test_clock
#include "VideoDepacketizer.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>

int NegotiatedVideoFormat, AppVersionQuad[4];
STREAM_CONFIGURATION StreamConfig;
DECODER_RENDERER_CALLBACKS VideoCallbacks;
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;
bool CaptureTimingEnabled;
bool LiGetCurrentHostDisplayHdrMode(void) { return false; }
static bool rfi;
static int keyframe_requests, reports;
static uint32_t first_lost, last_lost;
bool isReferenceFrameInvalidationEnabled(void) { return rfi; }
void LiRequestIdrFrame(void) { ++keyframe_requests; }
void connectionDetectedFrameLoss(uint32_t first, uint32_t last) {
    ++reports; first_lost = first; last_lost = last;
    if (!rfi) ++keyframe_requests; // What ControlStream.c does
}
void connectionReceivedCompleteFrame(uint32_t frame, bool ltr) { (void)frame; (void)ltr; }
void notifyKeyFrameReceived(void) {}
static void quiet(const char* format, ...) { (void)format; }

static uint32_t packet_index;
enum { P = 1, IDR = 2, AFTER_INVALIDATION = 5 };

static void receive(uint32_t frame, int type) {
    static const unsigned char idr[] = {0,0,0,1,0x67,1,2,3, 0,0,0,1,0x68,1,2,3, 0,0,0,1,0x65,0x80,1,2};
    static const unsigned char inter[] = {0,0,0,1,0x41,0x80,1,2};
    const unsigned char* data = type == IDR ? idr : inter;
    int size = type == IDR ? sizeof(idr) : sizeof(inter);
    int length = sizeof(RTP_PACKET) + sizeof(NV_VIDEO_PACKET) + 8 + size;
    int entry = (length + 15) & ~15;
    char* buffer = calloc(1, entry + sizeof(RTPV_QUEUE_ENTRY));
    PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)(buffer + sizeof(RTP_PACKET));
    unsigned char* payload = (unsigned char*)(video + 1);
    video->streamPacketIndex = packet_index++ << 8;
    video->frameIndex = frame;
    video->flags = FLAG_SOF | FLAG_EOF | FLAG_CONTAINS_PIC_DATA;
    payload[0] = 1; payload[3] = type;
    memcpy(payload + 8, data, size);
    PRTPV_QUEUE_ENTRY item = (PRTPV_QUEUE_ENTRY)(buffer + entry);
    item->packet = (PRTP_PACKET)buffer;
    item->length = length;
    item->receiveTimeUs = now_us;
    item->presentationTimeUs = now_us;
    queueRtpPacket(item);
    now_us += 16667;
}

// The number of the one frame waiting for the decoder, or 0
static int take(int status) {
    VIDEO_FRAME_HANDLE handle; PDECODE_UNIT unit;
    if (!LiPollNextVideoFrame(&handle, &unit)) return 0;
    int frame = unit->frameNumber;
    LiCompleteVideoFrame(handle, status);
    return frame;
}

static void start(bool invalidation, int capabilities, int quad3) {
    rfi = invalidation;
    keyframe_requests = reports = 0;
    packet_index = 0;
    NegotiatedVideoFormat = VIDEO_FORMAT_H264;
    AppVersionQuad[0] = 7; AppVersionQuad[1] = 1; AppVersionQuad[2] = 450; AppVersionQuad[3] = quad3;
    ListenerCallbacks.logMessage = quiet;
    VideoCallbacks.capabilities = CAPABILITY_PULL_RENDERER | capabilities;
    initializeVideoDepacketizer(1024);
    receive(1, IDR); assert(take(DR_OK) == 1);
    receive(2, P); assert(take(DR_OK) == 2);
    assert(keyframe_requests == 0 && reports == 0);
}
static void stop(void) { stopVideoDepacketizer(); destroyVideoDepacketizer(); }

int main(void) {
    // Default: a loss costs a keyframe.
    start(false, 0, -1);
    notifyFrameLost(3, false);
    receive(4, P); assert(take(DR_OK) == 0 && keyframe_requests == 1);
    receive(5, P); assert(take(DR_OK) == 0);
    receive(6, IDR); assert(take(DR_OK) == 6);
    assert(reports == 0);
    stop();

    // Invalidation: frames wait until the PC's answer, and no keyframe is asked for.
    start(true, 0, -1);
    notifyFrameLost(3, false);
    assert(reports == 1 && first_lost == 3 && last_lost == 3);
    receive(4, P); assert(take(DR_OK) == 0 && reports == 2 && last_lost == 4);
    receive(5, AFTER_INVALIDATION); assert(take(DR_OK) == 5);
    receive(6, P); assert(take(DR_OK) == 6);
    assert(keyframe_requests == 0);
    // The decoder refuses what follows a loss: a keyframe.
    notifyFrameLost(7, false);
    receive(8, AFTER_INVALIDATION); assert(take(DR_NEED_IDR) == 8 && keyframe_requests == 1);
    receive(9, AFTER_INVALIDATION); assert(take(DR_OK) == 0);
    receive(10, IDR); assert(take(DR_OK) == 10);
    // The PC never answers: a keyframe after 300 ms, asked for once.
    notifyFrameLost(11, false);
    int frame = 12;
    for (; frame < 28; ++frame) { receive(frame, P); assert(take(DR_OK) == 0); }
    assert(keyframe_requests == 1);
    for (; frame < 40; ++frame) { receive(frame, P); assert(take(DR_OK) == 0); }
    assert(keyframe_requests == 2);
    receive(frame, IDR); assert(take(DR_OK) == frame);
    // A later loss gets the whole time again.
    notifyFrameLost(frame + 1, false);
    receive(frame + 2, P); assert(take(DR_OK) == 0 && keyframe_requests == 2);
    receive(frame + 3, AFTER_INVALIDATION); assert(take(DR_OK) == frame + 3);
    assert(keyframe_requests == 2);
    stop();

    // Intra refresh: decoding continues with the next complete frame.
    start(false, CAPABILITY_INTRA_REFRESH, -1);
    notifyFrameLost(3, false);
    receive(4, P); assert(take(DR_OK) == 4);
    receive(6, P); assert(take(DR_OK) == 6); // The gap is only seen here
    assert(keyframe_requests == 0 && reports == 0);
    receive(7, P); assert(take(DR_NEED_IDR) == 7 && keyframe_requests == 1);
    receive(8, P); assert(take(DR_OK) == 0);
    receive(9, IDR); assert(take(DR_OK) == 9);
    stop();

    // GeForce Experience has no such option, so it keeps recovering with keyframes.
    start(false, CAPABILITY_INTRA_REFRESH, 0);
    notifyFrameLost(3, false);
    receive(4, P); assert(take(DR_OK) == 0 && keyframe_requests == 1);
    stop();
    return 0;
}
"""

LOSS_TEST = r"""
#include "VideoStream.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>
int main(void) {
    struct { RTP_PACKET rtp; char extension[4]; NV_VIDEO_PACKET video; } packet = {0};
    int length = sizeof(packet), dropped = 0;
    packet.rtp.header = FLAG_EXTENSION;
    for (int frame = 1; frame <= 600; ++frame)
        for (int i = 0; i < 10; ++i) {
            packet.rtp.sequenceNumber = i;
            packet.video.frameIndex = LE32(frame);
            assert(!isDiscardedByLossTest(&packet.rtp, length));
        }
    LiSetVideoLossTest(300);
    for (int frame = 1; frame <= 600; ++frame)
        for (int i = 0; i < 10; ++i) {
            packet.rtp.sequenceNumber = i;
            packet.video.frameIndex = LE32(frame);
            bool lost = isDiscardedByLossTest(&packet.rtp, length);
            assert(!lost || frame == 299 || frame == 599);
            dropped += lost;
        }
    assert(dropped == 10);
    packet.video.frameIndex = LE32(299);
    packet.rtp.sequenceNumber = 0;
    assert(!isDiscardedByLossTest(&packet.rtp, sizeof(RTP_PACKET)));
    return 0;
}
int NegotiatedVideoFormat = VIDEO_FORMAT_H265;
"""


@unittest.skipUnless(sys.platform.startswith('linux'), 'ELF section-GC harness uses the Linux builder')
class LossRecoveryPatchTests(unittest.TestCase):
    def run_c(self, code, *sources):
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)
            (p / 'test.c').write_text(code)
            subprocess.run([os.environ.get('HOST_CC', 'clang'), '-std=gnu11', '-O1', '-w',
                            '-DUSE_MBEDTLS', '-DHAS_SOCKLEN_T', '-ffunction-sections', '-fdata-sections',
                            '-I' + str(COMMON / 'src'), '-I' + str(COMMON / 'enet/include'),
                            '-I' + str(ROOT / 'third_party/mbedtls/include'), str(p / 'test.c'),
                            *(str(COMMON / 'src' / name) for name in sources),
                            '-pthread', '-Wl,--gc-sections', '-o', str(p / 'check')], check=True)
            subprocess.run([str(p / 'check')], check=True, timeout=30)

    def test_each_method_recovers_and_falls_back_to_a_keyframe(self):
        self.run_c(DEPACKETIZER, 'LinkedBlockingQueue.c', 'ByteBuffer.c', 'Platform.c',
                   'VideoPacketRing.c')

    def test_loss_test_discards_half_of_one_frame_in_n(self):
        self.run_c(LOSS_TEST)


if __name__ == '__main__':
    unittest.main()
