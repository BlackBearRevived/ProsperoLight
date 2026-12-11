# Contributing

[@BlackBearRevived](https://github.com/BlackBearRevived) maintains ProsperoLight. Open issues and pull requests in [the project repository](https://github.com/BlackBearRevived/ProsperoLight).

Before opening a change:

1. Run `make test` and `make lint`; add a focused unit or integration regression
   for behavior changed by the patch.
2. Run `make`; it must reproduce the clean-room `runtime/libc.prx` digest.
3. Confirm the build reports zero static FSELF errors.
4. Do not commit `.env`, `build/`, `dist/`, `.local/`, proprietary PRXs, game files, SDK
   binaries, generated `runtime/libc.prx`, console dumps, keys, or credentials.
5. Include the firmware and loader context for platform-specific behavioral
   claims.
6. Name release tags with the exact `sce_sys/param.json` `contentVersion`
   (`N.NNN.NNN`, without a leading zero or a `v` prefix). The files a release
   changes and the tagging steps are in [Releasing](docs/RELEASING.md).

Use a project copyright line and a `GPL-3.0-or-later` SPDX header in new
project-owned source, scripts, workflows and tooling files that support comments.
Credit the author or ProsperoLight contributors. Preserve existing copyright
notices and third-party license headers when editing a file. See [LICENSE](LICENSE)
and [third-party notices](THIRD_PARTY_NOTICES.md) for repository licensing.

Changes to `tooling/native/` must include a deterministic host check and a
narrowly scoped static-format regression. Loader-visible changes also require
hardware results before release.
