# The app folder, the release ZIP and the PKG

Every build creates and validates `dist/<TITLE_ID>/`, the complete title
folder:

```bash
make app
```

On Windows, `./build.ps1` runs the same build through WSL.

Tagged GitHub Releases and every CI build attach four files (the steps to make a
release are in [Releasing](RELEASING.md)):

- `<TITLE_ID>.zip`, the app folder. To install it, extract the ZIP and upload
  its `<TITLE_ID>/` folder to `/data/homebrew`; see [Deployment](DEPLOYMENT.md).
- `<TITLE_ID>.pkg`, a fake-signed PS5 package (FPKG) of the same folder, built
  and verified in CI by a pinned, hash-checked
  [ps5-pkgkit](https://github.com/BlackBearRevived/ps5-pkgkit) release. Install
  it with a package installer instead of copying the folder.
- `ProsperoLight-<version>-source.tar.gz`, the complete source of the build:
  the repository at that commit plus every dependency it was built from, as
  fetched and patched (see [Dependencies](DEPENDENCIES.md)).
- `SHA256SUMS`, the checksums of the other three files.

Install one or the other, not both: the folder and the package register the
same title ID.

No filesystem image is built. The `.ffpkg` (UFS2) image, the raw `.exfat` image
and the compressed `.ffpfsc` image of earlier versions are gone, with
`make ffpkg`, `make exfat`, `make ffpfsc`, `make packages` and the
`DEPLOY_FORMAT` variable. If an old `<TITLE_ID>.ffpkg`, `<TITLE_ID>.exfat` or
`<TITLE_ID>.ffpfsc` is still in a directory the loader scans, delete it before
installing the folder: a folder and an image with the same title ID must not
both be in the loader's scan paths.

The PKG is fake-signed, not a signed retail package. CI builds it; no local
target does.
