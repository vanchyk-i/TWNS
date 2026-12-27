# Nintendo Switch FFmpeg 7.1 libnx TLS recipe

This directory holds the `switch-ffmpeg` package recipe used for TWNS. It adds
Nintendo Switch/libnx TLS support so FFmpeg can open HTTPS Twitch playlists
directly, plus the H.264 reference and NVTEGRA hardware-frame transfer guards.

The recipe downloads the official FFmpeg 7.1 source archive and verifies its
SHA-256 hash. Generated source trees, packages and static libraries are not
committed to the repository.

## Build

TWNS builds its dependencies in Docker with `scripts/switch/build-deps.sh`,
which applies the same patches. To build only this package in the devkitPro
MSYS2 shell, run from this directory:

```bash
makepkg -Csf --noconfirm
```
