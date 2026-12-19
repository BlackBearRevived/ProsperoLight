# Dependencies

Every third-party dependency of ProsperoLight is declared in one file,
`deps.json`, and placed by one tool, `tools/deps.py`. The repository contains
no upstream source code, no submodules and no copied trees: what the build uses
is fetched at the exact commit or SHA-256 the manifest names, checked, and
patched from `patches/`.

## Where things go

| What | Where | Tracked in git |
| --- | --- | --- |
| The pins: URL, commit or SHA-256, version, licence, purpose, update rule | `deps.json` | yes |
| ProsperoLight's changes to an upstream source | `patches/<name>/NNNN-*.patch` | yes |
| Upstream sources the app compiles | `third_party/<name>/` | no (ignored) |
| SDKs, toolchains and prebuilt archives | `.deps/` | no (ignored) |
| Downloaded archives, by SHA-256 | `.deps/downloads/` | no (ignored) |
| Licence texts of statically linked libraries | `third_party/licenses/` | yes |
| Noto font subsets made by `tools/i18n/prepare_fonts.py` | `third_party/fonts/i18n/` | yes |

Code written for ProsperoLight lives in ProsperoLight's own tree (`src/`,
`include/`, `tools/`), not in `third_party/`.

## Everyday use

The build fetches what it needs, so `make app` and `make test` work from a fresh
clone. To fetch everything in advance (for example before going offline):

```sh
make deps            # fetch every entry of deps.json
make deps-verify     # check that what is placed matches deps.json
```

`python3 tools/deps.py list` shows every entry, `python3 tools/deps.py path
<name>` where it goes, and `python3 tools/deps.py fetch --group source` fetches
only the sources the app compiles.

Two environment variables change how fetching behaves:

- `DEPS_OFFLINE=1` uses only what is already in `.deps/downloads` and the
  existing checkouts; nothing is downloaded.
- `DEPS_FORCE=1` lets a fetch replace a checkout that has local changes. The
  old checkout is moved to `.deps/attic/`, never deleted.

## Updating a dependency

Each entry can carry a `track` rule: the tags it follows (`v3.6.*` keeps
mbedTLS on its LTS branch) or the branch it follows. Upstream is asked with
`git ls-remote`, without any API token.

```sh
make deps-outdated                       # what has a newer version
make deps-update NAME=mbedtls            # move one entry to its newest allowed version
make deps-update NAME=mbedtls TO=v3.6.5  # or to a given tag, branch or commit
make deps-update NAME=all                # every tracked entry
```

An update rewrites the entry in `deps.json` (commit, SHA-256, submodule pins),
fetches the new version, applies the patches and regenerates the table in
`THIRD_PARTY_NOTICES.md`. If a patch no longer applies, the update stops and
says which one; nothing is written. Review the result with `git diff`, build,
test and commit `deps.json` and `THIRD_PARTY_NOTICES.md` together.

Every Monday the "Dependency updates" workflow (`.github/workflows/deps-update.yml`)
does the same in CI and gathers every dependency that moved into one pull
request, on the branch `deps/update`. Each run rebuilds that branch from `main`
and updates the open pull request instead of opening another, so there is at
most one. A dependency whose patches no longer apply is held back and listed in
the description; refresh the patch and move it with `make deps-update`. A fix
pushed to `deps/update` by someone other than the bot stops the workflow from
rebuilding the branch until it is merged or deleted. The pull request is opened
by the repository's dependency GitHub App, so it is built and tested like any
other and can be approved. The workflow gets a token for one
run from the app's client ID and private key, the `DEPS_APP_CLIENT_ID` and
`DEPS_APP_PRIVATE_KEY` secrets of the `ProsperoLight` environment; the app needs
Contents and Pull requests read/write on this repository. Without those secrets
the workflow uses its own token: the pull request still opens, but GitHub starts
no build for it.

## Changing upstream code

Never edit a fetched tree and leave it: `make deps-verify` reports the change,
and the next fetch refuses to run over it. Keep the change as a patch instead:

1. `python3 tools/deps.py fetch <name>` places the source with the existing
   patches applied.
2. Edit the files in `third_party/<name>/`.
3. Write the patch from the checkout:
   `git -C third_party/<name> diff > patches/<name>/NNNN-short-name.patch`.
   For a new patch, first commit the existing state in the checkout
   (`git -C third_party/<name> add -A && git -C third_party/<name> commit -m base`)
   so that the diff holds only the new change; a fetch puts the checkout back
   at the pinned commit afterwards.
4. `DEPS_FORCE=1 python3 tools/deps.py fetch <name>` places the source again
   from the pin plus all patches, and `make deps-verify` confirms it.

Patches are applied in name order with `git apply`. Each `patches/<name>/`
folder has a README saying where its changes come from.

### Refreshing a patch

When an update reports that a patch no longer applies, fetch the previous
version (`git stash` the manifest change, or check out the old `deps.json`),
look at what the patch changes, then fetch the new version with the patch moved
aside, make the same change by hand and write the patch again as above. A patch
whose change is now upstream is deleted.

## Releases and mirrors

Each release carries `ProsperoLight-<version>-source.tar.gz`, written by
`python3 tools/deps.py bundle`: the repository at the release commit plus every
upstream source tree the build used, exactly as fetched and patched, with the
stamps that record each pin. It builds without network access to the original
upstreams once extracted (`DEPS_OFFLINE=1`). `make deps-bundle` writes the same
archive locally.

Archives can also be fetched from a mirror. Entries list their own `mirrors`
(zlib falls back to zlib.net/fossils), and setting the top-level `"mirror"` of
`deps.json` to a base URL adds `<mirror>/<name>-<sha256 prefix>-<file>` as a last
resort for every archive. No mirror is configured yet.

## The manifest

```json
{
  "name": "mbedtls",
  "kind": "git",
  "url": "https://github.com/Mbed-TLS/mbedtls.git",
  "version": "v3.6.4",
  "commit": "c765c831…",
  "path": "third_party/mbedtls",
  "groups": ["source"],
  "license": "Apache-2.0 OR GPL-2.0-or-later",
  "purpose": "TLS for pairing and the control stream",
  "track": {"type": "tag", "pattern": "v3.6.*"}
}
```

| Field | Meaning |
| --- | --- |
| `kind` | `git` (a commit of a repository) or `archive` (a file checked by SHA-256) |
| `commit` | git: the full 40-character commit; what is checked out |
| `submodules` | git: path → commit of each submodule, checked after checkout |
| `sparse` | git: non-cone sparse-checkout patterns; only these files are placed |
| `sha256` | archive: the SHA-256 of the downloaded file |
| `strip`, `include` | archive: leading path levels to drop, and the members to extract |
| `extract` | archive: `false` places the file itself (zlib's tarball, a header) |
| `version` | the release name; `{version}` in `url`, `mirrors`, `path` and `include` is replaced by it |
| `mirrors` | archive: further URLs tried in order |
| `path` | where it is placed, relative to the repository |
| `groups` | names for `fetch --group` (`source`, `native`, `test`, `pyrowave`, …) |
| `track` | the update rule: `{"type": "tag", "pattern": …, "strip_prefix": …, "repo": …}` or `{"type": "branch", "branch": …}` |
| `bundle` | whether the release source bundle carries it (default: git entries yes, archives no) |
| `license`, `purpose`, `homepage` | for the notices table |

`python3 tools/deps.py lint` (run by `make lint`) checks the manifest, that the
notices table is current, that every `patches/` folder belongs to an entry and
that nothing placed outside `.deps/` can be committed.

## Not in the manifest

- The RADV build patches in `tools/pyrowave/patches/radv/` are applied by
  PS5_Vulkan's own build to the Mesa sources it stages (docs/PYROWAVE.md);
  the sources themselves are pinned here as `PS5_Mesa`.
- PS5_Vulkan fetches its own toolchain pieces under its checkout's `.deps/`.
- Host tools (LLVM, CMake, Python packages) come from the system or
  `tools/requirements-build.txt` (tools/install-host-dependencies.sh).
- The Noto subsets in `third_party/fonts/i18n/` are generated and committed;
  their source fonts are not yet pinned.
