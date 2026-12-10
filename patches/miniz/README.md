# miniz patches

miniz's release tag carries the amalgamated sources (`miniz*.c`, `miniz*.h`) but not
the `miniz_export.h` its CMake build generates. `0001-static-export-header.patch` adds
that header for a static build (`MINIZ_EXPORT` empty), so the self-update helper and
its test compile the files directly.
