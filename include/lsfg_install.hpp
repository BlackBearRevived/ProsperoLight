// ps5-native-app-boilerplate / ProsperoLight - Location and identity of the player's LSFG resource
// file. Copyright (C) 2026 ProsperoLight contributors SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <sys/stat.h>

namespace prosperolight::postdecode::lsfg
{
// This private file is independent of the install, sandbox and shader cache.
inline constexpr char directory[] = "/data/prosperolight/lossless";
inline constexpr char dll[] = "/data/prosperolight/lossless/Lossless.dll";

// Steam 3.2.2.0, validated against the pinned translator and PS5 FP16 path.
inline constexpr uint32_t file_bytes = 7521280;
inline constexpr std::array<uint8_t, 32> digest = {
    0x62, 0x6b, 0x19, 0x6d, 0x79, 0x96, 0x06, 0xcd, 0x42, 0x50, 0xb7, 0xb2, 0x9e, 0x04, 0x22, 0x86,
    0x92, 0xab, 0x70, 0xcf, 0x56, 0xa5, 0xd1, 0xbb, 0xb5, 0x6d, 0x74, 0x8c, 0x82, 0x19, 0xf0, 0xeb};

// The launcher checks metadata only. The stream checks the exact bytes
// it passes to the translator before any GPU resource is created from them.
inline bool installed()
{
    struct stat info
    {
    };
    return stat(dll, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == file_bytes;
}
inline constexpr char ls1_cache[] = "/data/prosperolight/lossless/LS1.bin";
inline constexpr uint32_t ls1_bytes = 484644;
inline bool ls1_installed()
{
    struct stat info
    {
    };
    return installed() && stat(ls1_cache, &info) == 0 && S_ISREG(info.st_mode) &&
           info.st_size == ls1_bytes;
}
} // namespace prosperolight::postdecode::lsfg
