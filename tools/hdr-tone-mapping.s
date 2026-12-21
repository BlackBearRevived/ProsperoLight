// ps5-native-app-boilerplate - HDR tone mapping block of the native (HEVC) HDR pixel shader.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The curve of include/hdr_tone_mapping.hpp on PQ-coded R (v2), G (v1) and B (v0):
//   out = min(x, knee) + third * (1 - (1 - t)^3),   t = clamp((x - knee) * inverse, 0, 1)
// The constants are the unused fourth lanes of the YCbCr matrix the shader already loads:
//   s55 = knee, s59 = inverse, s43 = third.
// v3-v8 are free here: the values they held were consumed by the matrix.
// tools/hdr-tone-mapping-shader.py assembles this and appends the branch to the export.
    v_subrev_f32_e32 v3, s55, v2
    v_subrev_f32_e32 v4, s55, v1
    v_subrev_f32_e32 v5, s55, v0
    v_mul_f32_e64 v3, s59, v3 clamp
    v_mul_f32_e64 v4, s59, v4 clamp
    v_mul_f32_e64 v5, s59, v5 clamp
    v_sub_f32_e32 v3, 1.0, v3
    v_sub_f32_e32 v4, 1.0, v4
    v_sub_f32_e32 v5, 1.0, v5
    v_mul_f32_e32 v6, v3, v3
    v_mul_f32_e32 v7, v4, v4
    v_mul_f32_e32 v8, v5, v5
    v_mul_f32_e32 v3, v6, v3
    v_mul_f32_e32 v4, v7, v4
    v_mul_f32_e32 v5, v8, v5
    v_sub_f32_e32 v3, 1.0, v3
    v_sub_f32_e32 v4, 1.0, v4
    v_sub_f32_e32 v5, 1.0, v5
    v_min_f32_e32 v2, s55, v2
    v_min_f32_e32 v1, s55, v1
    v_min_f32_e32 v0, s55, v0
    v_mad_f32 v2, s43, v3, v2
    v_mad_f32 v1, s43, v4, v1
    v_mad_f32 v0, s43, v5, v0
