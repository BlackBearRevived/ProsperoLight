# PyroWave patches

Applied to Themaister/pyrowave at the commit `deps.json` pins (bitstream ID `186f0393`).

- `0001-decoder-reject-short-block.patch`: `Decoder::push_packet` rejects a block
  shorter than its header, so a duplicate block with no payload can no longer spin the
  decoder on hostile or corrupted input. From Punktfunk's patch 0008.
- `0002-c-api-diagnostics.patch`: Granite's errors stay visible in the C API build when
  `PROSPEROLIGHT_PYROWAVE_DIAGNOSTICS` is defined. No bitstream, shader or decoder
  change.

They were in `tools/pyrowave/patches/` before. The RADV patches in
`tools/pyrowave/patches/radv/` are different: PS5_Vulkan's build applies them to the
Mesa sources it stages (docs/PYROWAVE.md).
