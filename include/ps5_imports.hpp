/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Imports the system software does not have. The PS5 loader does not refuse
 * to start an app that calls a function its system software lacks: it leaves
 * that import at address 0, and the first call jumps there. System software
 * 4.50 has no sceVideoOutVrrUnpegFromFixedRate, so starting a stream crashed
 * on it (#82).
 */

#ifndef PS5_IMPORTS_HPP
#define PS5_IMPORTS_HPP

#include <cstddef>
#include <cstdint>

// What a wrapper answers in place of a missing import: the kernel's "function
// not implemented" (ENOSYS), so callers take it for a refusal.
#define PS5_IMPORT_MISSING 0x8002004eu

namespace prosperolight::imports
{

// Whether an imported function was found. The address goes through a
// volatile pointer: the compiler would otherwise assume a function's address
// is never 0 and drop the check.
template <typename Function>
inline bool Resolved(Function *function)
{
    Function *volatile address = function;
    return address != nullptr;
}

// The import slots in [begin, end) still 0 after loading. Every other slot is
// filled by the loader: imports with their address, the app's own pointers
// with their place. Up to capacity of them go to found; returns how many
// there are.
inline std::size_t Unresolved(const std::uintptr_t *begin, const std::uintptr_t *end,
                              const std::uintptr_t **found, std::size_t capacity)
{
    std::size_t count = 0;
    for (const std::uintptr_t *slot = begin; slot < end; ++slot)
    {
        if (*slot != 0)
            continue;
        if (count < capacity)
            found[count] = slot;
        ++count;
    }
    return count;
}

} // namespace prosperolight::imports

#endif
