# ps5-native-app-boilerplate - The wait for late audio packets in the patched moonlight-common-c.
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

# The real queue on a fake clock.
QUEUE = r"""
#include "Limelight-internal.h"
static uint64_t now_us = 1000000;
static uint64_t test_clock(void) { return now_us; }
#define PltGetMicroseconds test_clock
#include "RtpAudioQueue.c"
#undef NDEBUG // Limelight-internal.h defines it
#include <assert.h>

int AppVersionQuad[4] = {7, 1, 450, -1}, AudioPacketDuration;
STREAM_CONFIGURATION StreamConfig;
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;
static void quiet(const char* format, ...) { (void)format; }
static RTP_AUDIO_QUEUE queue;
static int played, concealed;

static void receive(uint16_t sequence) {
    struct { RTP_PACKET rtp; char data[16]; } packet = {0};
    packet.rtp.packetType = 97;
    packet.rtp.sequenceNumber = sequence;
    packet.rtp.timestamp = sequence * AudioPacketDuration;
    int result = RtpaAddPacket(&queue, &packet.rtp, sizeof(packet));
    if (RTPQ_HANDLE_NOW(result)) ++played;
    if (RTPQ_PACKET_READY(result)) {
        uint16_t length;
        PRTP_PACKET next;
        while ((next = RtpaGetQueuedPacket(&queue, 0, &length)) != NULL) {
            if (length) ++played; else ++concealed;
            free(next);
        }
    }
}

static void start(int duration_ms, bool reordering) {
    ListenerCallbacks.logMessage = quiet;
    AudioPacketDuration = duration_ms;
    RtpaInitializeQueue(&queue);
    receive(100); // The queue starts with the next block
    for (int i = 104; i < 108; ++i) receive(i);
    if (reordering) receive(100);
    assert(queue.receivedOosData == reordering);
    played = concealed = 0;
}

int main(void) {
    for (int duration = 5; duration <= 10; duration += 5) {
        uint64_t wait_us = (4 * duration + 10) * 1000;

        // Packet 109 comes after the next block has started, within the wait.
        start(duration, true);
        receive(108); receive(110); receive(111);
        now_us += 4 * duration * 1000;
        receive(112);
        assert(played == 1 && concealed == 0);
        now_us += 9000;
        receive(109);
        receive(113);
        assert(played == 6 && concealed == 0);
        RtpaCleanupQueue(&queue);

        // It never comes: concealed right after the wait.
        start(duration, true);
        receive(108); receive(110); receive(111);
        now_us += wait_us;
        receive(112);
        assert(played == 1 && concealed == 0);
        now_us += 1;
        receive(113);
        assert(played == 5 && concealed == 1);
        RtpaCleanupQueue(&queue);

        // A link that delivers in order doesn't wait.
        start(duration, false);
        receive(108); receive(110); receive(111); receive(112);
        assert(played == 4 && concealed == 1);
        RtpaCleanupQueue(&queue);
    }
    return 0;
}
"""


@unittest.skipUnless(sys.platform.startswith('linux'), 'ELF section-GC harness uses the Linux builder')
class AudioFecWaitPatchTests(unittest.TestCase):
    def test_late_audio_gets_the_block_length_and_10_ms(self):
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)
            (p / 'test.c').write_text(QUEUE)
            subprocess.run([os.environ.get('HOST_CC', 'clang'), '-std=gnu11', '-O1', '-g', '-w',
                            '-DUSE_MBEDTLS', '-DHAS_SOCKLEN_T', '-ffunction-sections', '-fdata-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I' + str(COMMON / 'src'), '-I' + str(COMMON / 'enet/include'),
                            '-I' + str(COMMON / 'nanors'), '-I' + str(COMMON / 'nanors/deps'),
                            '-I' + str(COMMON / 'nanors/deps/obl'),
                            '-I' + str(ROOT / 'third_party/mbedtls/include'), str(p / 'test.c'),
                            *(str(COMMON / name) for name in (
                                'nanors/rs.c', 'nanors/deps/obl/oblas_common.c',
                                'nanors/deps/obl/oblas_lite.c', 'src/Platform.c')),
                            '-pthread', '-Wl,--gc-sections', '-o', str(p / 'check')], check=True)
            subprocess.run([str(p / 'check')], check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
