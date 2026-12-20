# ps5-native-app-boilerplate patches

ProsperoLight builds the boilerplate's `examples/update-check`, `examples/self-update`
and `examples/self-update-helper` at the commit `deps.json` pins (only those folders are
checked out). The guides are the boilerplate's `docs/UPDATE_CHECK.md` and
`docs/SELF_UPDATE.md`.

`0001-prosperolight-update-check.patch`:

- `update_check.h` and `self_update.h` name the catalog's site as prosperostore.net.
- `console_curl.c` leaves out the functions ProsperoLight already defines (listed at
  the top of the file).
- `self_update_ps5.c` includes `self_update_paths.h`, ProsperoLight's own
  (`include/self_update_paths.h`), which names the helper, the app's `param.json` and
  the sequence file: with filesystem access the app's folder is not `/app0` and its
  settings are not in `/download0`.

`0002-content-version-from-release-name.patch`:

- `update_check.c` uses the app file's `version` when its `content_version` is null or
  missing and `version` has a content version's shape (`N.NNN.NNN` or `NN.NNN.NNN`).
  The catalog leaves `content_version` null for versions without a leading zero, as
  ProsperoLight's have been since 1.000.200 (darkxex/ProsperoStore#70), and without
  this the check answers "unknown" and the launcher offers nothing. A name such as
  `1.1.0` is still no content version. `tests/test_self_update.cpp`
  (`test_null_content_version`) covers it.

The helper the app sends to the console's payload loader is built with the
boilerplate's own Makefile (`make self-update-helper`, with `ROOT` set to this
repository so it reads ZIP archives with the pinned miniz). Every package carries
`build/self-update/self-updater.elf`. `make test-self-update` runs the engine against
the helper on the PC (`tests/test_self_update.cpp`).

The build links PacBrew's libcurl (`PACBREW_PACKAGES`) and wraps `fcntl`. The launcher
asks once per launch on its worker thread (`CheckForUpdate` in
`src/launcher/launcher_ps5.cpp`); the view shows the offer, the progress and a failure
(`update_modal` in `src/launcher/launcher_view.cpp`), and `main` closes the app once
the update is staged.

For trying it before a release is listed: a build made with `UPDATE_DEV_OFFER=1` takes
the offer from `update-offer.txt` in the app's folder (five lines: new content version,
release name, ZIP on GitHub, SHA-256, size; further lines are the release notes)
instead of the catalog. It skips the catalog's signature: never ship such a build.
`UPDATE_AUTO_ACCEPT=<seconds>` makes it accept the offer by itself.
