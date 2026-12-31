// ProsperoLight - offscreen Vulkan test support
// ps5-native-app-boilerplate
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cassert>
extern "C" int32_t sceAgcSuspendPoint()
{
    return 0;
}
#if !TEST_STATIC_GRANITE
void Util::register_thread_index(unsigned)
{
}
#endif
#if !TEST_PYROWAVE_CODEC
extern "C" pyrowave_result pyrowave_create_device(const pyrowave_device_create_info *,
                                                  pyrowave_device *)
{
    return PYROWAVE_SUCCESS;
}
extern "C" pyrowave_result pyrowave_device_set_queue_type(pyrowave_device, VkQueueFlagBits)
{
    return PYROWAVE_SUCCESS;
}
extern "C" void pyrowave_device_destroy(pyrowave_device)
{
    assert(false);
}
#endif
