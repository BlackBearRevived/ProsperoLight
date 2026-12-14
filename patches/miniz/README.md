# miniz patches

miniz's release tag carries the amalgamated sources (`miniz*.c`, `miniz*.h`) but not
the `miniz_export.h` its CMake build generates. `0001-static-export-header.patch` adds
that header for a static build (`MINIZ_EXPORT` empty), so the self-update helper and
its test compile the files directly.

`0002-inline-under-strict-iso.patch`: from 3.1, `miniz.h` defines `MZ_FORCEINLINE` as
nothing whenever `__STRICT_ANSI__` is set (`-std=c11`, `-std=c++20`), so its static
zlib-compatible wrappers become unused functions and `-Wall -Werror` builds (the helper's
`updater.cpp`, `tests/test_self_update.cpp`) fail. The patch keeps `inline` for C99 and
later and for C++, which all have it; only C89 keeps the empty definition.
