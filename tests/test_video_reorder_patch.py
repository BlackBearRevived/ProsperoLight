# ps5-native-app-boilerplate - Waiting for late packets in the patched moonlight-common-c.
# Copyright (C) 2026 LedyBacer and ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT / 'third_party/moonlight-common-c'

# The real queue and its real FEC decoder, on a fake clock.
QUEUE = r"""
#include "Limelight-internal.h"
static uint64_t now_us = 1000000;
static uint64_t test_clock(void) { return now_us; }
#define PltGetMicroseconds test_clock
#include "RtpVideoQueue.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>

int NegotiatedVideoFormat = VIDEO_FORMAT_H264, AppVersionQuad[4] = {7, 1, 450, -1};
STREAM_CONFIGURATION StreamConfig = {.packetSize = 128};
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;
bool isReferenceFrameInvalidationEnabled(void) { return false; }
void connectionSawFrame(uint32_t frame) { (void)frame; }
void connectionSendFrameFecStatus(PSS_FRAME_FEC_STATUS status) { (void)status; }
static void quiet(const char* format, ...) { (void)format; }
static int lost;
void notifyFrameLost(unsigned int frame, bool speculative) { (void)frame; (void)speculative; ++lost; }

static RTP_VIDEO_QUEUE queue;
static unsigned char delivered[4096]; // Data packets per frame
static uint32_t last_delivered;
enum { DATA = 4, PARITY = 2, TOTAL = DATA + PARITY, RECEIVE = 128 + MAX_RTP_HEADER_SIZE };

static unsigned char payload(uint32_t frame, int block, int index, int at) {
    return (unsigned char)(frame * 17 + block * 5 + index * 31 + at);
}

void queueRtpPacket(PRTPV_QUEUE_ENTRY entry) {
    if (NegotiatedVideoFormat == VIDEO_FORMAT_PYROWAVE) { free(entry->packet); return; } // May have gaps
    PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)((char*)entry->packet + MAX_RTP_HEADER_SIZE);
    uint32_t frame = video->frameIndex;
    int block = (video->multiFecBlocks >> 4) & 3, index = delivered[frame] % DATA;
    assert(frame >= last_delivered && !entry->isParity && !entry->isLost);
    last_delivered = frame;
    // Every byte is right and in order, also in a packet that FEC restored
    for (int i = MAX_RTP_HEADER_SIZE + sizeof(*video); i < RECEIVE; ++i)
        assert(((unsigned char*)entry->packet)[i] == payload(frame, block, index, i));
    ++delivered[frame];
    free(entry->packet);
}

static uint16_t first_sequence = 100;
static int blocks = 1; // FEC blocks per frame

// Packet `index` of a block: 0-3 are data, 4 and 5 parity
static char* make(uint32_t frame, int block, int index) {
    char* shards[TOTAL];
    for (int i = 0; i < TOTAL; ++i) {
        shards[i] = calloc(1, RECEIVE + sizeof(RTPV_QUEUE_ENTRY));
        for (int at = MAX_RTP_HEADER_SIZE + sizeof(NV_VIDEO_PACKET); at < RECEIVE && i < DATA; ++at)
            shards[i][at] = payload(frame, block, i, at);
        PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)(shards[i] + MAX_RTP_HEADER_SIZE);
        ((PRTP_PACKET)shards[i])->header = FLAG_EXTENSION;
        video->flags = FLAG_CONTAINS_PIC_DATA | (i == 0 ? FLAG_SOF : 0) | (i == DATA - 1 ? FLAG_EOF : 0);
        video->multiFecBlocks = block << 4 | (blocks - 1) << 6;
        video->frameIndex = LE32(frame);
    }
    reed_solomon* rs = reed_solomon_new(DATA, PARITY);
    assert(reed_solomon_encode(rs, (uint8_t**)shards, TOTAL, RECEIVE) == 0);
    reed_solomon_release(rs);
    for (int i = 0; i < TOTAL; ++i) if (i != index) free(shards[i]);
    PRTP_PACKET packet = (PRTP_PACKET)shards[index];
    PNV_VIDEO_PACKET video = (PNV_VIDEO_PACKET)(shards[index] + MAX_RTP_HEADER_SIZE);
    packet->header = FLAG_EXTENSION;
    packet->sequenceNumber = first_sequence + ((frame - 1) * blocks + block) * TOTAL + index;
    packet->timestamp = frame * 1500;
    video->frameIndex = LE32(frame);
    video->multiFecBlocks = block << 4 | (blocks - 1) << 6;
    video->fecInfo = LE32((uint32_t)DATA << 22 | index << 12 | 50 << 4);
    return shards[index];
}

static void receive(uint32_t frame, int block, int index) {
    char* packet = make(frame, block, index);
    PRTPV_QUEUE_ENTRY entry = (PRTPV_QUEUE_ENTRY)(packet + RECEIVE);
    entry->receiveTimeUs = now_us;
    if (RtpvAddUnorderedPacket(&queue, (PRTP_PACKET)packet, RECEIVE, entry) != RTPF_RET_QUEUED)
        free(packet);
}
static void whole(uint32_t frame) {
    for (int block = 0; block < blocks; ++block)
        for (int i = 0; i < TOTAL; ++i) receive(frame, block, i);
}
// What the receive thread does when the socket stays empty
static void until(uint64_t time_us) {
    uint64_t deadline;
    while ((deadline = RtpvGetHeldPacketDeadlineUs(&queue)) != 0 && deadline <= time_us) {
        if (now_us < deadline) now_us = deadline;
        RtpvExpireHeldPackets(&queue, now_us);
    }
    now_us = time_us;
}
static RTP_VIDEO_STATS stats(void) { RTP_VIDEO_STATS s; RtpvGetStats(&queue, &s); return s; }

static void start(int fec_blocks, uint16_t sequence) {
    RtpvCleanupQueue(&queue);
    memset(delivered, 0, sizeof(delivered));
    last_delivered = lost = 0;
    blocks = fec_blocks;
    first_sequence = sequence;
    ListenerCallbacks.logMessage = quiet;
    RtpvInitializeQueue(&queue);
    queue.nextContiguousSequenceNumber = sequence; // Hosts start at 0; this allows any start
}
// The same, on a link that has reordered packets. Frames 1 and 2 are over.
static void start_reordering(int fec_blocks, uint16_t sequence) {
    start(fec_blocks, sequence);
    receive(1, 0, 1); receive(1, 0, 0);
    for (int i = 2; i < TOTAL; ++i) receive(1, 0, i);
    for (int block = 1; block < blocks; ++block)
        for (int i = 0; i < TOTAL; ++i) receive(1, block, i);
    whole(2);
    assert(queue.receivedOosData && lost == 0 && queue.currentFrameNumber == 3);
}

int main(void) {
    // In order: nothing is held, and a loss is reported with the next frame's first packet.
    start(1, 100);
    whole(1);
    receive(2, 0, 0); receive(2, 0, 1); receive(2, 0, 2);
    receive(3, 0, 0);
    assert(lost == 1 && RtpvGetHeldPacketDeadlineUs(&queue) == 0);
    for (int i = 1; i < TOTAL; ++i) receive(3, 0, i);
    assert(delivered[3] == DATA);
    // A whole missing frame as well
    receive(5, 0, 0);
    assert(lost == 2 && RtpvGetHeldPacketDeadlineUs(&queue) == 0);
    // Parity after a complete frame is no reordering
    assert(!queue.receivedOosData);

    // The first late packet costs its frame, but the next frame already waits.
    start(1, 100);
    whole(1);
    receive(2, 0, 0); receive(2, 0, 1); receive(2, 0, 2);
    receive(3, 0, 0);
    receive(2, 0, 3);
    assert(lost == 1 && queue.receivedOosData && delivered[2] == 0);
    receive(3, 0, 1); receive(3, 0, 2);
    receive(4, 0, 0);
    assert(delivered[3] == 0 && lost == 1);
    receive(3, 0, 3);
    assert(delivered[3] == DATA && lost == 1 && stats().frameCountReorderSaved == 1);
    for (int i = 1; i < TOTAL; ++i) receive(4, 0, i);
    assert(delivered[4] == DATA && queue.heldPacketList.count == 0);

    // A late parity packet restores a lost one while the next frame waits complete.
    start_reordering(1, 100);
    receive(3, 0, 0); receive(3, 0, 2); receive(3, 0, 3);
    now_us += 16000; whole(4);
    assert(delivered[3] == 0 && delivered[4] == 0);
    now_us += 10000; receive(3, 0, 5);
    assert(delivered[3] == DATA && delivered[4] == DATA && lost == 0);

    // The wait ends 40 ms after the incomplete frame's first packet, not later.
    start_reordering(1, 100);
    uint64_t began = now_us;
    receive(3, 0, 0);
    now_us += 16000; whole(4);
    now_us += 16000; whole(5); receive(6, 0, 0);
    assert(RtpvGetHeldPacketDeadlineUs(&queue) == began + 40000);
    until(began + 39999);
    assert(delivered[4] == 0 && lost == 0);
    until(began + 40000);
    assert(delivered[3] == 0 && delivered[4] == DATA && delivered[5] == DATA && lost == 1);
    assert(queue.heldPacketList.count == 0 && stats().frameCountReorderExpired == 1);
    // Frame 6 has its own time
    for (int i = 1; i < DATA; ++i) receive(6, 0, i);
    assert(delivered[6] == DATA && lost == 1);

    // No packet of a frame has arrived yet: at 120 FPS more than three later ones follow,
    // and none of them may push out those that already wait.
    start_reordering(1, 100);
    began = now_us;
    for (int frame = 4; frame <= 8; ++frame) { whole(frame); now_us += 7000; }
    assert(last_delivered == 2 && lost == 0);
    whole(3);
    for (int frame = 3; frame <= 8; ++frame) assert(delivered[frame] == DATA);
    assert(lost == 0 && stats().frameCountReorderSaved == 1);
    // It never arrives: one loss, everything else is shown.
    for (int frame = 10; frame <= 14; ++frame) { whole(frame); now_us += 7000; }
    until(now_us + 40000);
    for (int frame = 10; frame <= 14; ++frame) assert(delivered[frame] == DATA);
    assert(lost == 1);

    // The host continues far ahead: no wait.
    receive(200, 0, 0);
    assert(queue.currentFrameNumber == 200 && queue.heldPacketList.count == 0);

    // FEC blocks of one frame overtake each other.
    start_reordering(3, 100);
    receive(3, 0, 0); receive(3, 0, 1);
    for (int i = 0; i < TOTAL; ++i) receive(3, 2, i);
    for (int i = 0; i < TOTAL; ++i) receive(3, 1, i);
    assert(delivered[3] == 0 && lost == 0);
    receive(3, 0, 3); receive(3, 0, 2);
    assert(delivered[3] == 3 * DATA && lost == 0 && queue.currentFrameNumber == 4);
    // A block that stays away costs only its frame.
    for (int i = 0; i < TOTAL; ++i) receive(4, 0, i);
    for (int i = 0; i < TOTAL; ++i) receive(4, 2, i);
    now_us += 16000; whole(5);
    until(now_us + 40000);
    assert(delivered[4] == 0 && delivered[5] == 3 * DATA && lost == 1);

    // Held packets are limited; the oldest go first, and no packet is lost by it.
    start_reordering(1, 100);
    uint32_t frame = 4;
    for (; queue.currentFrameNumber == 3; ++frame) whole(frame);
    assert((frame - 4) * TOTAL >= 2048 && (frame - 5) * TOTAL <= 2048);
    until(now_us + 40000);
    for (uint32_t i = 4; i < frame; ++i) assert(delivered[i] == DATA);
    // Stopping with held packets frees them (the leak check sees it)
    whole(frame + 1);
    assert(queue.heldPacketList.count == TOTAL);

    // Jitter across the wrap of the sequence number: every packet comes up to 30 ms late,
    // and each frame loses one. Nothing else is lost.
    start_reordering(2, 65535 - 40 * 2 * TOTAL);
    static struct { uint64_t at; uint32_t frame; int block, index; } packets[200 * 2 * TOTAL];
    int count = 0;
    unsigned seed = 7;
    began = now_us;
    for (uint32_t f = 3; f < 200; ++f)
        for (int i = 0; i < 2 * TOTAL; ++i) {
            seed = seed * 1103515245 + 12345;
            if (i == (int)(f % (2 * TOTAL))) continue;
            int at = count++;
            uint64_t arrival = began + f * 16667 + (seed >> 8) % 30000;
            for (; at > 0 && packets[at - 1].at > arrival; --at) packets[at] = packets[at - 1];
            packets[at].at = arrival; packets[at].frame = f;
            packets[at].block = i / TOTAL; packets[at].index = i % TOTAL;
        }
    for (int i = 0; i < count; ++i) {
        until(packets[i].at);
        receive(packets[i].frame, packets[i].block, packets[i].index);
    }
    until(now_us + 40000);
    for (uint32_t f = 1; f < 200; ++f) assert(delivered[f] == 2 * DATA);
    assert(lost == 0 && stats().frameCountReorderSaved > 50 && stats().frameCountReorderExpired == 0);

    // PyroWave keeps its own rules.
    start_reordering(1, 100);
    NegotiatedVideoFormat = VIDEO_FORMAT_PYROWAVE;
    receive(3, 0, 0); receive(4, 0, 0);
    assert(queue.currentFrameNumber == 4 && RtpvGetHeldPacketDeadlineUs(&queue) == 0);

    RtpvCleanupQueue(&queue);
    return 0;
}
"""

# The receive thread's wait on a real socket
SOCKET_WAIT = r"""
#include "VideoStream.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>
#include <arpa/inet.h>
static uint64_t deadline;
uint64_t RtpvGetHeldPacketDeadlineUs(PRTP_VIDEO_QUEUE queue) { (void)queue; return deadline; }
int main(void) {
    char data[16];
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t size = sizeof(address);
    rtpSocket = socket(AF_INET, SOCK_DGRAM, 0);
    assert(bind(rtpSocket, (struct sockaddr*)&address, size) == 0);
    assert(getsockname(rtpSocket, (struct sockaddr*)&address, &size) == 0);
    assert(setNonFatalRecvTimeoutMs(rtpSocket, UDP_RECV_POLL_TIMEOUT_MS) == 0);
#define SEND() assert(sendto(rtpSocket, "abc", 3, 0, (struct sockaddr*)&address, size) == 3)

    // Nothing held: the socket's own timeout
    uint64_t start = PltGetMicroseconds();
    assert(receiveBeforeHeldPacketDeadline(data, sizeof(data), false) == 0);
    assert(PltGetMicroseconds() - start >= 90000);
    // Held: until the deadline, never before it
    start = PltGetMicroseconds();
    deadline = start + 20500;
    assert(receiveBeforeHeldPacketDeadline(data, sizeof(data), false) == 0);
    assert(PltGetMicroseconds() >= deadline && PltGetMicroseconds() - start < 90000);
    // A packet that is already there comes before an overdue deadline
    SEND();
    assert(receiveBeforeHeldPacketDeadline(data, sizeof(data), false) == 3);
    assert(receiveBeforeHeldPacketDeadline(data, sizeof(data), false) == 0);
    close(rtpSocket);
    return 0;
}
"""


@unittest.skipUnless(sys.platform.startswith('linux'), 'ELF section-GC harness uses the Linux builder')
class VideoReorderPatchTests(unittest.TestCase):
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
                            *(str(COMMON / name) for name in sources),
                            '-pthread', '-Wl,--gc-sections', '-o', str(p / 'check')], check=True)
            subprocess.run([str(p / 'check')], check=True, timeout=60)

    def test_late_packets_complete_their_frame(self):
        self.run_c(QUEUE, 'nanors/rs.c', 'nanors/deps/obl/oblas_common.c',
                   'nanors/deps/obl/oblas_lite.c', 'src/Platform.c', 'src/VideoPacketRing.c')

    def test_the_receive_thread_wakes_for_the_deadline(self):
        self.run_c(SOCKET_WAIT, 'src/PlatformSockets.c', 'src/Platform.c')


if __name__ == '__main__':
    unittest.main()
