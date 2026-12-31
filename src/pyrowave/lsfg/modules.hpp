// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lsfg_install.hpp"
#include <mbedtls/sha256.h>
#include <cstdint>
#include <span>
#include <vector>
#include <map>
#include <array>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <cstring>
#include <optional>
#include <tuple>
namespace pl_lsfg
{
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using f32 = float;
#include "../../../build/lsfg/modules.inc"
inline VideoCore::FrameGen::ShaderModules load(const char *path)
{
    namespace install = prosperolight::postdecode::lsfg;
    if (!path || !*path)
        throw std::runtime_error("Missing Lossless.dll path");
#ifdef __PROSPERO__
    if (std::strcmp(path, install::dll) || !install::installed())
        throw std::runtime_error("LSFG needs the verified private DLL in the lossless folder");
#endif
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(path, "rb"), fclose);
    if (!file || fseek(file.get(), 0, SEEK_END))
        throw std::runtime_error("LSFG DLL unavailable");
    auto n = ftell(file.get());
    if (n != install::file_bytes || fseek(file.get(), 0, SEEK_SET))
        throw std::runtime_error("LSFG DLL size");
    std::vector<u8> bytes(n);
    std::array<u8, 32> digest{};
    if (fread(bytes.data(), 1, bytes.size(), file.get()) != bytes.size() ||
        fgetc(file.get()) != EOF || ferror(file.get()) ||
        mbedtls_sha256(bytes.data(), bytes.size(), digest.data(), 0) || digest != install::digest)
        throw std::runtime_error("LSFG requires an intact Lossless.dll 3.2.2.0");
    VideoCore::FrameGen::ShaderModules modules;
    if (VideoCore::FrameGen::decode(bytes, modules) != VideoCore::FrameGen::LosslessStatus::Ok ||
        modules.size() != 25)
        throw std::runtime_error("Unsupported Lossless.dll");
    return modules;
}
} // namespace pl_lsfg
