# ps5-native-app-boilerplate - PyroWave frames whose last packets are lost.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""moonlight-common-c patch 0011: the wait before such a frame is delivered."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT / 'third_party/moonlight-common-c'

# The real reassembly queue on a fake clock. The receive thread is played by
# until(): it expires the pending frame at each microsecond without a packet.
QUEUE = r"""
#include "Limelight-internal.h"
static uint64_t now_us = 1000000;
static uint64_t test_clock(void) { return now_us; }
#define PltGetMicroseconds test_clock
#include "RtpVideoQueue.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>

enum { PACKETS = 40, CRITICAL = 5, PAYLOAD = 64, HEADERS = sizeof(RTP_PACKET) + 4 + sizeof(NV_VIDEO_PACKET) };

int NegotiatedVideoFormat = VIDEO_FORMAT_PYROWAVE, AppVersionQuad[4] = {7, 1, 431, -1};
uint32_t SunshineFeatureFlags;
STREAM_CONFIGURATION StreamConfig;
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;
bool isReferenceFrameInvalidationEnabled(void) { return false; }
void connectionSawFrame(uint32_t frame) {}
void connectionSendFrameFecStatus(PSS_FRAME_FEC_STATUS status) {}
void notifyFrameLost(unsigned int frame, bool speculative) {}

static RTP_VIDEO_QUEUE queue;
static unsigned delivered, received, lost; // Frames, and the last one's packets
static uint64_t delivered_us, due_us;
static uint64_t due(uint32_t timestamp) { return due_us; }

void queueRtpPacket(PRTPV_QUEUE_ENTRY entry) {
    PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)((char*)entry->packet + sizeof(RTP_PACKET) + 4);
    if (video->flags & FLAG_SOF) received = lost = 0;
    if (entry->isLost) ++lost; else ++received;
    if (video->flags & FLAG_EOF) { ++delivered; delivered_us = now_us; }
    free(entry->packet);
}

static uint16_t first_sequence;
static uint32_t frame;
static int parity_percent;

static void start(uint16_t sequence, uint64_t due_at) {
    RtpvCleanupQueue(&queue);
    RtpvInitializeQueue(&queue);
    LiSetVideoReassemblyDeadlineCallback(due_at ? due : NULL);
    due_us = due_at;
    first_sequence = queue.nextContiguousSequenceNumber = sequence;
    frame = 1;
    delivered = 0;
    now_us = 1000000;
}

// Packet `index` of the current frame, as it leaves the socket
static void packet(int index) {
    int size = StreamConfig.packetSize + MAX_RTP_HEADER_SIZE;
    char* buffer = calloc(1, size + sizeof(RTPV_QUEUE_ENTRY));
    PRTP_PACKET rtp = (PRTP_PACKET)buffer;
    PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)(buffer + sizeof(*rtp) + 4);
    rtp->header = 0x80 | FLAG_EXTENSION;
    rtp->sequenceNumber = (uint16_t)(first_sequence + index);
    rtp->timestamp = frame * 1500;
    video->frameIndex = LE32(frame);
    video->streamPacketIndex = LE32((uint32_t)(uint16_t)(first_sequence + index) << 8);
    video->flags = FLAG_CONTAINS_PIC_DATA | (index == 0 ? FLAG_SOF : 0) | (index == PACKETS - 1 ? FLAG_EOF : 0);
    video->fecInfo = LE32((uint32_t)PACKETS << 22 | (uint32_t)index << 12 | (uint32_t)parity_percent << 4);
    video->multiFecFlags = 0x10;
    if (index == 0) {
        unsigned char* header = (unsigned char*)(video + 1);
        video->extraFlags = NV_VIDEO_PACKET_EXTRA_FLAG_PYROWAVE_RECORD_START;
        header[0] = 0x01;
        header[6] = CRITICAL;
    }
    if (RtpvAddPacket(&queue, rtp, HEADERS + PAYLOAD, (PRTPV_QUEUE_ENTRY)(buffer + size)) != RTPF_RET_QUEUED)
        free(buffer);
}

static void packets(int from, int to) {
    for (int i = from; i < to; ++i) { packet(i); now_us += 10; }
    now_us -= 10; // The time of the last packet
}

static void until(uint64_t time_us) {
    while (now_us < time_us) { ++now_us; RtpvExpirePendingFrame(&queue, now_us); }
}

static void next_frame(void) { first_sequence += PACKETS; ++frame; }

static unsigned tail_lost(void) {
    RTP_VIDEO_STATS stats;
    RtpvGetStats(&queue, &stats);
    return stats.frameCountTailLost;
}

// The last packets are lost: delivered `wait_us` after the last one that arrived
static void lost_tail(uint16_t sequence, uint64_t due_at, uint64_t wait_us) {
    start(sequence, due_at);
    packets(0, PACKETS - 3);
    uint64_t last_us = now_us;
    until(last_us + wait_us - 1);
    assert(delivered == 0);
    until(last_us + wait_us);
    assert(delivered == 1 && received == PACKETS - 3 && lost == 3 && tail_lost() == 1);
    // Packets that were only late change nothing, and the next frame is complete
    packets(PACKETS - 3, PACKETS);
    next_frame();
    packets(0, PACKETS);
    until(now_us + 10000);
    assert(delivered == 2 && received == PACKETS && lost == 0 && tail_lost() == 1);
}

// The host pauses for `pause_us` after every tenth packet
static void pauses(uint64_t pause_us, uint64_t due_at) {
    start(100, due_at);
    for (int n = 1; n <= 20; ++n) {
        for (int i = 0; i < PACKETS; i += 10) {
            packets(i, i + 10);
            until(now_us + pause_us);
        }
        assert(delivered == n && received == PACKETS && lost == 0);
        next_frame();
    }
    assert(tail_lost() == 0);
}

int main(void) {
    StreamConfig.packetSize = sizeof(NV_VIDEO_PACKET) + PAYLOAD;
    reed_solomon_init();

    const uint64_t last_us = 1000000 + (PACKETS - 4) * 10; // of a frame without its tail
    lost_tail(100, 0, 3000);                    // No due time
    lost_tail(100, last_us + 50000, 3000);      // Due later
    lost_tail(100, last_us + 2000, 2000);       // Due during the silence
    lost_tail(100, last_us + 500, 1200);        // Due before the shortest wait
    lost_tail(100, 1, 1200);                    // Overdue
    lost_tail(65536 - PACKETS / 2, 0, 3000);    // The sequence number wraps
    lost_tail(65536 - PACKETS + 1, 0, 3000);    // It wraps in the lost tail

    pauses(800, 0);
    pauses(2500, 0);
    pauses(800, 1);                             // Even when every frame is overdue
    pauses(2500, UINT32_MAX);

    // Each packet restarts the wait
    start(100, 0);
    for (int i = 0; i < PACKETS - 1; ++i) { packet(i); until(now_us + 2900); }
    assert(delivered == 0);
    until(now_us + 100);
    assert(delivered == 1 && lost == 1 && tail_lost() == 1);

    // Reordered packets complete the frame, also when the last one comes first
    start(100, 1);
    packet(0);
    packet(PACKETS - 1);
    until(now_us + 200);
    for (int i = PACKETS - 2; i > 0; --i) packet(i);
    assert(delivered == 1 && received == PACKETS && lost == 0);
    next_frame();
    packets(0, PACKETS - 5);
    packets(PACKETS - 2, PACKETS - 1);
    until(now_us + 1100);
    packets(PACKETS - 5, PACKETS - 2);
    until(now_us + 1100);
    packet(PACKETS - 1);
    assert(delivered == 2 && received == PACKETS && lost == 0 && tail_lost() == 0);

    // A gap in the middle keeps its own, shorter waits and is not counted
    start(100, 0);
    packets(0, 20); packets(22, PACKETS);
    until(now_us + 999); assert(delivered == 0);
    until(now_us + 1); assert(delivered == 1 && lost == 2);
    start(100, 1);
    packets(0, 20); packets(22, PACKETS);
    until(now_us + 249); assert(delivered == 0);
    until(now_us + 1); assert(delivered == 1 && lost == 2 && tail_lost() == 0);

    // The due time is asked for again when the last packet arrives
    start(100, 1);
    packets(0, 20); packets(22, PACKETS - 1);
    due_us = now_us + 50000;
    packet(PACKETS - 1);
    until(now_us + 999); assert(delivered == 0);
    until(now_us + 1); assert(delivered == 1);

    // Without a critical packet the frame waits for the next one, as before
    start(100, 1);
    packets(0, CRITICAL - 1); packets(CRITICAL, PACKETS - 3);
    until(now_us + 20000);
    assert(delivered == 0);
    next_frame();
    packets(0, PACKETS);
    assert(delivered == 2 && lost == 0 && tail_lost() == 0);

    // If that critical packet was only late, the wait starts again
    start(100, 0);
    packets(0, CRITICAL - 1); packets(CRITICAL, PACKETS - 3);
    until(now_us + 5000);
    packet(CRITICAL - 1);
    until(now_us + 2999); assert(delivered == 0);
    until(now_us + 1); assert(delivered == 1 && lost == 3 && tail_lost() == 1);

    // Neither the first packet of the frame nor error correction may be missing
    start(100, 1);
    packets(1, PACKETS - 3);
    until(now_us + 20000);
    assert(delivered == 0);
    parity_percent = 20;
    start(100, 1);
    packets(0, PACKETS - 3);
    until(now_us + 20000);
    assert(delivered == 0);
    parity_percent = 0;

    // H.264 and HEVC never give up on a frame
    NegotiatedVideoFormat = VIDEO_FORMAT_H265;
    start(100, 1);
    packets(0, PACKETS - 3);
    until(now_us + 20000);
    assert(delivered == 0 && tail_lost() == 0);

    RtpvCleanupQueue(&queue);
    return 0;
}
"""

LOSS_TEST = r"""
#include "VideoStream.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>
int NegotiatedVideoFormat = VIDEO_FORMAT_PYROWAVE;
static int discarded(int frame, int packets, int block, int last_block, int* first) {
    struct { RTP_PACKET rtp; char extension[4]; NV_VIDEO_PACKET video; } packet = {0};
    int count = 0;
    packet.rtp.header = FLAG_EXTENSION;
    packet.video.frameIndex = LE32(frame);
    packet.video.multiFecBlocks = block << 4 | last_block << 6;
    for (int i = packets - 1; i >= 0; --i) {
        packet.video.fecInfo = LE32((uint32_t)packets << 22 | i << 12);
        if (isDiscardedByLossTest(&packet.rtp, sizeof(packet))) { ++count; *first = i; }
    }
    return count;
}
int main(void) {
    int first = -1;
    assert(discarded(299, 600, 0, 0, &first) == 0);
    LiSetVideoLossTest(300);
    assert(discarded(298, 600, 0, 0, &first) == 0);
    assert(discarded(299, 600, 0, 0, &first) == 14 && first == 586);
    assert(discarded(599, 1023, 1, 1, &first) == 14 && first == 1009);
    assert(discarded(299, 600, 0, 1, &first) == 0); // Not the frame's last block
    assert(discarded(299, 9, 0, 0, &first) == 4 && first == 5);
    assert(discarded(299, 1, 0, 0, &first) == 0);
    return 0;
}
"""


@unittest.skipUnless(sys.platform.startswith('linux'), 'ELF section-GC harness uses the Linux builder')
class LostTailPatchTests(unittest.TestCase):
    def run_c(self, code, *sources):
        # Patch 0010 (PR #266) moves packet buffers into this file
        ring = COMMON / 'src/VideoPacketRing.c'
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
                            *(str(COMMON / name) for name in sources), *([str(ring)] if ring.exists() else []),
                            '-pthread', '-Wl,--gc-sections', '-o', str(p / 'check')], check=True)
            subprocess.run([str(p / 'check')], check=True, timeout=60)

    def test_frames_without_their_last_packets_are_delivered_in_time(self):
        self.run_c(QUEUE, 'nanors/rs.c', 'nanors/deps/obl/oblas_common.c',
                   'nanors/deps/obl/oblas_lite.c', 'src/Platform.c')

    def test_loss_test_discards_the_end_of_one_frame_in_n(self):
        self.run_c(LOSS_TEST)


if __name__ == '__main__':
    unittest.main()
