# ps5-homebrew-ui patches

The launcher is built from the UI kit's `src/` at the release `deps.json` pins. Only
the parts the launcher uses are checked out (the `sparse` list in `deps.json` leaves
out the music player, artwork cache and the components ProsperoLight has no use for),
plus the fonts and stb headers the font baker reads.

`0001-prosperolight-launcher.patch` holds every change ProsperoLight made to the kit
while it was copied into this repository (merged up to 1.000.020 in #87):

- Text that does not fit scrolls (`ui/text_lane.hpp`, used by `ui/fonts.hpp`
  paragraphs and the components) instead of being cut with an ellipsis.
- `ui/flow_layout.hpp`, for rows that wrap.
- Drawing and start-up timing changes in `gfx/draw_list.*` and `gfx/gl_program.cpp`.
- `core/version.*` accepts ProsperoLight's `N.NNN.NNN` content versions as well as
  `NN.NNN.NNN`.

`0002-physical-keyboard.patch` lets a USB keyboard control the launcher (#225):

- `InputFrame::text` carries typed characters, and `ui/components/input_prompt.*`
  takes those that the field's own layouts can type.
- `ui/glyphs.*` can draw keys instead of controller buttons (`set_key_names`).

Changes that are useful outside ProsperoLight belong upstream in ps5-homebrew-ui;
once a release has them, `make deps-update NAME=ps5-homebrew-ui` and drop the hunks
from these patches.
