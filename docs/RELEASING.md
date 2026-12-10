# Releasing a new version

A release is one pull request that changes four files, then a tag. The tag's CI
run builds, attests and publishes everything; nothing is uploaded by hand.

Versions are `N.NNN.NNN` (for example `1.000.300`): no leading zero, no `v`
prefix. The tag, `contentVersion` and the changelog heading must be the same
string.

## 1. The release pull request

Branch `release/<version>` from an up-to-date `main` and edit:

| File | Change |
| --- | --- |
| `sce_sys/param.json` | `"contentVersion": "<version>"`. The launcher, the package and the update check all read the version from here; no other file holds it. |
| `CHANGELOG.md` | Rename `## Unreleased` to `## <version>`, exactly. The release job copies that section into the GitHub release notes and fails if the heading is missing. Give it the sections earlier releases have: `### Upgrading from <previous version>` first (what carries over, anything the user must do), the change sections, then `### Installation`. |
| `README.md` | The "Upgrading from …" line under the screenshot: link the new release notes (`releases/tag/<version>`) and name its main changes. |
| `.github/workflows/tooling.yml` | In "Build the release folder", add the version to the `case` list of validated releases, so it is built with the measured streaming settings (`FEC_SIMD=1 OPUS_SIMD=1 PERFORMANCE_DETAIL=1 FLIP_POLL_US=200 INPUT_POLL_US=2000 VIDEO_SLICES_PER_FRAME=8`) like every stable release. A version left out is built with plain `make app`. |

Only for a pre-release: also add the version to the `case` in "Publish GitHub
release", which marks it `--prerelease --latest=false`.

Title the pull request `Prepare stable release <version>` (or
`Prepare release <version>`).

## 2. Checks before merging

```sh
make lint
make test
make app FEC_SIMD=1 OPUS_SIMD=1 PERFORMANCE_DETAIL=1 FLIP_POLL_US=200 INPUT_POLL_US=2000 VIDEO_SLICES_PER_FRAME=8
# The release notes, as the release job extracts them; must print the section.
awk -v version="<version>" '$0 == "## " version { found=1; next } found && /^## / { exit } found { print } END { if (!found) exit 2 }' CHANGELOG.md
```

`dist/PPSA99002/sce_sys/param.json` must report the new version, and the pull
request's CI build must pass.

## 3. Tag and publish

After the pull request is merged:

```sh
git switch main && git pull
git tag <version>
git push origin <version>
```

The tag's run checks that the tag equals `contentVersion`, builds the release
folder, packs `PPSA99002.zip`, builds `PPSA99002.pkg` with ps5-pkgkit, writes
`ProsperoLight-<version>-source.tar.gz` and `SHA256SUMS`, attests them, and
publishes the GitHub release with the changelog section as its notes. A release
that already has a ZIP is never replaced: to redo one, delete the release first.

The in-app update check offers the new version once the prosperostore.net
catalog lists it; that listing is maintained outside this repository.

## What not to edit

- No source file holds the version; do not add one.
- Dependency pins (`deps.json`) change in their own pull requests
  (docs/DEPENDENCIES.md), not in the release pull request.
- Earlier changelog sections and earlier versions in the `case` lists stay as
  they are.
