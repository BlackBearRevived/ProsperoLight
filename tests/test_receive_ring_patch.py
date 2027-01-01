# ps5-native-app-boilerplate - PyroWave receive ring in the patched moonlight-common-c.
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

# The real receive and assembly threads on a real socket. Only the frame queue
# behind them is replaced: it checks every packet and can be held up.
STREAM = r"""
#include "Limelight-internal.h"
#include "VideoPacketRing.h"

// The numbers of the packets put into the ring, in the order the socket returned
// them. The system may reorder packets even on loopback; the ring must not.
static uint16_t socket_order[65536];
static uint16_t last_read;
static int read_socket(SOCKET s, char* buffer, int size, bool select, struct sockaddr* address, SOCKADDR_LEN* length);
static void push_packet(int length, uint64_t receive_time);
#define recvUdpSocket read_socket
#define VprPush push_packet
#include "VideoStream.c"
#undef recvUdpSocket
#undef VprPush
#include <arpa/inet.h>
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>

int NegotiatedVideoFormat = VIDEO_FORMAT_PYROWAVE, AppVersionQuad[4];
uint32_t EncryptionFeaturesEnabled;
uint16_t VideoPortNumber = 9;
struct sockaddr_storage RemoteAddr, LocalAddr;
SOCKADDR_LEN AddrLen;
SS_PING VideoPingPayload;
STREAM_CONFIGURATION StreamConfig;
DECODER_RENDERER_CALLBACKS VideoCallbacks;
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;

static atomic_uint received;  // Taken from the socket
static atomic_uint assembled; // Reached the frame queue
static atomic_uint expired, terminated;
static atomic_bool hold, held;
static _Atomic uint64_t deadline;
static atomic_uint required; // Sent before the deadline was set
static unsigned pushed, popped;
static PRTP_PACKET owned[64];
static unsigned owned_count;

static int read_socket(SOCKET s, char* buffer, int size, bool select, struct sockaddr* address, SOCKADDR_LEN* length) {
    int result = recvUdpSocket(s, buffer, size, select, address, length);
    if (result > 0) {
        bool encrypted = EncryptionFeaturesEnabled & SS_ENC_VIDEO;
        unsigned char* rtp = (unsigned char*)buffer + (encrypted ? sizeof(ENC_VIDEO_HEADER) : 0);
        last_read = rtp[2] << 8 | rtp[3];
        if (encrypted) last_read = ~last_read;
    }
    return result;
}
static void push_packet(int length, uint64_t receive_time) {
    socket_order[pushed++ % 65536] = last_read; // Published to the other thread by the push
    VprPush(length, receive_time);
}

void notifyVideoDatagramReceived(unsigned int bytes) { (void)bytes; atomic_fetch_add(&received, 1); }
void initializeVideoDepacketizer(int size) { (void)size; }
void stopVideoDepacketizer(void) {}
void destroyVideoDepacketizer(void) {}
bool LiWaitForNextVideoFrame(VIDEO_FRAME_HANDLE* handle, PDECODE_UNIT* unit) { (void)handle; (void)unit; return false; }
void LiCompleteVideoFrame(VIDEO_FRAME_HANDLE handle, int status) { (void)handle; (void)status; }
void RtpvInitializeQueue(PRTP_VIDEO_QUEUE queue) { memset(queue, 0, sizeof(*queue)); pushed = popped = 0; owned_count = 0; }
void RtpvCleanupQueue(PRTP_VIDEO_QUEUE queue) {
    (void)queue;
    while (owned_count) VprFreePacket(owned[--owned_count]);
}
uint32_t RtpvGetCurrentFrameNumber(PRTP_VIDEO_QUEUE queue) { (void)queue; return 0; }
uint64_t RtpvGetPendingFrameDeadlineUs(PRTP_VIDEO_QUEUE queue) { (void)queue; return deadline; }
bool RtpvPendingFrameDeadlineIsPrecise(PRTP_VIDEO_QUEUE queue) { (void)queue; return false; }
bool RtpvExpirePendingFrame(PRTP_VIDEO_QUEUE queue, uint64_t now) {
    (void)queue;
    assert(now >= deadline);
    assert(atomic_load(&assembled) >= atomic_load(&required)); // Never with those still waiting
    deadline = 0;
    atomic_fetch_add(&expired, 1);
    return true;
}
void RtpvGetStats(PRTP_VIDEO_QUEUE queue, PRTP_VIDEO_STATS stats) { (void)queue; (void)stats; }
uint64_t RtpvGetHeldPacketDeadlineUs(PRTP_VIDEO_QUEUE queue) { (void)queue; return 0; }
void RtpvExpireHeldPackets(PRTP_VIDEO_QUEUE queue, uint64_t now) { (void)queue; (void)now; }
int RtpvAddUnorderedPacket(PRTP_VIDEO_QUEUE queue, PRTP_PACKET packet, int length, PRTPV_QUEUE_ENTRY entry) {
    (void)queue;
    receivedFullFrame = true;
    // PltGetMicroseconds() can step back by one when its seconds roll over
    assert(entry->receiveTimeUs != 0 && entry->receiveTimeUs <= PltGetMicroseconds() + 1);
    assert(length == StreamConfig.packetSize);
    if (hold) {
        held = true;
        while (hold) PltSleepMs(1);
        held = false;
    }
    assert(packet->sequenceNumber == socket_order[popped++ % 65536]);
    for (int i = sizeof(*packet); i < length; ++i)
        assert(((unsigned char*)packet)[i] == (unsigned char)(packet->sequenceNumber + i));
    // Frames keep their packets for a while, and give them back in one go
    if (owned_count == 64) while (owned_count) VprFreePacket(owned[--owned_count]);
    atomic_fetch_add(&assembled, 1);
    if (packet->sequenceNumber % 7 == 0) return RTPF_RET_REJECTED;
    owned[owned_count++] = packet;
    return RTPF_RET_QUEUED;
}

// "Encryption" of the test: the packet follows the header with every byte inverted
PPLT_CRYPTO_CONTEXT PltCreateCryptoContext(unsigned char window) { (void)window; return NULL; }
void PltDestroyCryptoContext(PPLT_CRYPTO_CONTEXT context) { (void)context; }
bool PltDecryptMessage(PPLT_CRYPTO_CONTEXT context, int algorithm, int flags,
                       unsigned char recordType, unsigned int sequenceNumber, unsigned char* key, int keyLength,
                       unsigned char* iv, int ivLength, unsigned char* tag, int tagLength,
                       unsigned char* input, int inputLength, unsigned char* output, int* outputLength) {
    (void)context; (void)algorithm; (void)flags; (void)recordType; (void)sequenceNumber; (void)key; (void)keyLength;
    (void)iv; (void)ivLength; (void)tag; (void)tagLength;
    for (int i = 0; i < inputLength; ++i) output[i] = ~input[i];
    *outputLength = inputLength;
    return true;
}

static int setup(int f, int w, int h, int r, void* c, int d) { (void)f; (void)w; (void)h; (void)r; (void)c; (void)d; return 0; }
static void nothing(void) {}
static void quiet(const char* format, ...) { (void)format; }
static void on_terminated(int error) { (void)error; atomic_fetch_add(&terminated, 1); }

static int sender;
static struct sockaddr_in target;
static uint16_t sequence;
static unsigned sent;
static unsigned lost; // Dropped by the ring in the stall that is too long for it

static void start(bool encrypted) {
    received = assembled = expired = terminated = 0;
    hold = held = false;
    deadline = 0;
    sequence = 0;
    sent = lost = 0;
    EncryptionFeaturesEnabled = encrypted ? SS_ENC_VIDEO : 0;
    initializeVideoStream();
    assert(startVideoStream(NULL, 0) == 0);
    assert(useReceiveRing);
    socklen_t length = sizeof(target);
    assert(getsockname(rtpSocket, (struct sockaddr*)&target, &length) == 0);
    target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
}
static void stop(void) {
    hold = false;
    stopVideoStream();
    assert(terminated == 0);
    destroyVideoStream();
    LI_VIDEO_RECEIVE_STATS stats;
    assert(!LiGetVideoReceiveStats(&stats));
}

static void wait_for(atomic_uint* counter, unsigned threshold) {
    uint64_t begin = PltGetMillis();
    while (atomic_load(counter) < threshold) {
        if (PltGetMillis() - begin >= 20000) {
            LI_VIDEO_RECEIVE_STATS value = {0};
            LiGetVideoReceiveStats(&value);
            fprintf(stderr, "Timed out waiting for %s=%u: sent=%u received=%u assembled=%u expired=%u "
                    "ring_packets=%llu overflow=%llu high_water=%u\n",
                    counter == &received ? "received" : counter == &assembled ? "assembled" : "expired",
                    threshold, sent, atomic_load(&received), atomic_load(&assembled), atomic_load(&expired),
                    (unsigned long long)value.packets, (unsigned long long)value.overflowPackets, value.highWater);
            abort();
        }
        sched_yield();
    }
}
static void send_packet(void) {
    unsigned char packet[sizeof(ENC_VIDEO_HEADER) + 2048] = {0};
    unsigned char* data = packet + (EncryptionFeaturesEnabled ? sizeof(ENC_VIDEO_HEADER) : 0);
    int length = StreamConfig.packetSize;
    PRTP_PACKET rtp = (PRTP_PACKET)data;
    for (int i = sizeof(*rtp); i < length; ++i) data[i] = (unsigned char)(sequence + i);
    rtp->sequenceNumber = BE16(sequence);
    ++sequence;
    if (EncryptionFeaturesEnabled) for (int i = 0; i < length; ++i) data[i] = ~data[i];
    // Bounded by what the receive thread has taken, not by what was assembled. A
    // busy test machine then slows the test down instead of losing packets.
    if (sent >= 32) wait_for(&received, sent - 32);
    // Nor may slow assembly fill the ring, except where the test holds it up.
    if (!hold && sent - lost >= 4096) wait_for(&assembled, sent - lost - 4096);
    length += (int)(data - packet);
    assert(sendto(sender, packet, length, 0, (struct sockaddr*)&target, sizeof(target)) == length);
    ++sent;
}
static LI_VIDEO_RECEIVE_STATS stats(void) {
    LI_VIDEO_RECEIVE_STATS value;
    assert(LiGetVideoReceiveStats(&value));
    return value;
}

int main(void) {
    // 10 ms at 800 Mbps
    enum { PAUSE = 800000000 / 8 / 100 / 1392 + 1 };

    PltTicksInit(); // Like initializePlatform(); time zero means "unknown"
    PltSleepMs(1);
    StreamConfig.packetSize = 1392;
    ListenerCallbacks.logMessage = quiet;
    ListenerCallbacks.connectionTerminated = on_terminated;
    VideoCallbacks = (DECODER_RENDERER_CALLBACKS){ .setup = setup, .start = nothing, .stop = nothing,
        .cleanup = nothing, .capabilities = CAPABILITY_DIRECT_SUBMIT };
    AppVersionQuad[0] = 7;
    ((struct sockaddr_in*)&RemoteAddr)->sin_family = AF_INET;
    ((struct sockaddr_in*)&RemoteAddr)->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ((struct sockaddr_in*)&LocalAddr)->sin_family = AF_INET;
    AddrLen = sizeof(struct sockaddr_in);
    sender = socket(AF_INET, SOCK_DGRAM, 0);
    assert(sender >= 0);

    // Assembly held up again and again for as many packets as 10 ms bring
    for (int encrypted = 0; encrypted < 2; ++encrypted) {
        start(encrypted);
        for (int pause = 0; pause < 40; ++pause) {
            hold = true;
            for (int i = 0; i < PAUSE; ++i) send_packet();
            wait_for(&received, sent); // All of it left the socket meanwhile
            assert(held && assembled <= sent - PAUSE);
            hold = false;
            for (int i = 0; i < 500; ++i) send_packet();
            wait_for(&assembled, sent);
        }
        LI_VIDEO_RECEIVE_STATS value = stats();
        assert(value.packets == sent && value.overflowPackets == 0);
        assert(value.capacity == 8192 && value.highWater >= PAUSE - 1 && value.highWater < 2000);
        assert(value.maxWaitUs > 0);
        stop();
    }

    // A frame is only given up once nothing is left in the socket or the ring
    start(false);
    for (int i = 0; i < 3000; ++i) {
        for (int j = 0; j < 5; ++j) send_packet();
        if (deadline == 0) { required = sent; deadline = PltGetMicroseconds() + 50; }
    }
    wait_for(&assembled, sent);
    wait_for(&expired, 1);
    assert(stats().overflowPackets == 0);
    stop();

    // A stall longer than the ring: the excess is counted, and the stream recovers
    start(false);
    hold = true;
    for (int i = 0; i < 9000; ++i) send_packet();
    wait_for(&received, sent);
    LI_VIDEO_RECEIVE_STATS full = stats();
    assert(full.overflowPackets == 9000 - 8192 && full.packets == 8192 && full.highWater == 8191);
    lost = (unsigned)full.overflowPackets;
    hold = false;
    wait_for(&assembled, 8192);
    for (int i = 0; i < 20000; ++i) send_packet();
    wait_for(&assembled, sent - lost);
    assert(stats().overflowPackets == full.overflowPackets);
    stop();

    // The stream can stop while packets wait
    start(false);
    hold = true;
    for (int i = 0; i < 1000; ++i) send_packet();
    stop();
    return 0;
}
"""


@unittest.skipUnless(sys.platform.startswith('linux'), 'ELF section-GC harness uses the Linux builder')
class ReceiveRingPatchTests(unittest.TestCase):
    def run_c(self, *flags):
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)
            (p / 'test.c').write_text(STREAM)
            subprocess.run([os.environ.get('HOST_CC', 'clang'), '-std=gnu11', '-O1', '-g', '-w',
                            '-DUSE_MBEDTLS', '-DHAS_SOCKLEN_T', '-ffunction-sections', '-fdata-sections', *flags,
                            '-I' + str(COMMON / 'src'), '-I' + str(COMMON / 'enet/include'),
                            '-I' + str(ROOT / 'third_party/mbedtls/include'), str(p / 'test.c'),
                            *(str(COMMON / 'src' / name) for name in
                              ('VideoPacketRing.c', 'Platform.c', 'PlatformSockets.c')),
                            '-pthread', '-Wl,--gc-sections', '-o', str(p / 'check')], check=True)
            subprocess.run([str(p / 'check')], check=True, timeout=120)

    def test_paused_assembly_loses_no_packets(self):
        self.run_c('-fsanitize=address,undefined', '-fno-sanitize-recover=all')

    def test_threads_share_the_ring_without_races(self):
        self.run_c('-fsanitize=thread')


if __name__ == '__main__':
    unittest.main()
