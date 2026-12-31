# Eden LSFG patch

ProsperoLight maintains this adaptation against the Eden revision pinned in
`deps.json`. Only one midpoint and one output image are needed. The PS5
adapter supplies a fixed-capacity list of image barriers for command recording.

Populate the alpha ring for every captured input. Move the three-input beta
pass to generation so cold starts, resets and bypasses never read incomplete
history. This ordering is specific to the 2× adapter.

The dependency is fetched as an archive. `prepare-lsfg.py` verifies the archive,
extracts only the required sources into a temporary directory, applies the patch
and builds the local adapter includes. No external DLL is a build input.
