# Third-party decoders

These files are copied unchanged from their upstream projects. They are compiled through the small `codec_*.c` files in `source/`, with compiler warnings turned off because the code is not ours. Update them by replacing the files with a newer upstream version and running `make test` and `make`.

| File | Upstream | Version | Commit | License |
| --- | --- | --- | --- | --- |
| `dr_mp3.h` | [mackron/dr_libs](https://github.com/mackron/dr_libs) | v0.7.5 (unreleased) | `dfbebc36e7a17a0f9511798c1bd77d96f0e74413` | Public domain or MIT-0 (see end of file) |
| `dr_flac.h` | [mackron/dr_libs](https://github.com/mackron/dr_libs) | v0.13.5 (unreleased) | `dfbebc36e7a17a0f9511798c1bd77d96f0e74413` | Public domain or MIT-0 (see end of file) |
| `stb_vorbis.c` | [nothings/stb](https://github.com/nothings/stb) | v1.25 | `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | Public domain or MIT (see end of file) |
| `stb_image.h` | [nothings/stb](https://github.com/nothings/stb) | v2.34 | `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | Public domain or MIT (see end of file) |
| `fdk-aac/` | [fdk-aac](https://sourceforge.net/projects/opencore-amr/) (Fraunhofer FDK AAC) | 2.0.3 | release `fdk-aac-2.0.3.tar.gz` (SHA-256 `829b6b89eef382409cda6857fd82af84fabb63417b08ede9ea7a553f811cb79e`) | Fraunhofer's own (see `fdk-aac/NOTICE`; it grants no patent licence) |

Only the libraries the AAC decoder needs were taken from `fdk-aac` (no encoder, and no MIPS code); the files themselves are unmodified. It is C++, compiled by its own rule in the Makefile. Deleting the folder builds the app without M4A.

`stb_image.h` decodes cover art (JPEG and PNG only, see `codec_image.c`). Its own notes say it isn't hardened against deliberately malicious images; the app only reads pictures from the listener's SD card, and `cover.c` checks an image's size before decoding it.

## Certificate authorities

`cacert.pem` is the list of certificate authorities trusted by Mozilla, as published by the curl project (https://curl.se/docs/caextract.html, "Certificate data from Mozilla as of Thu Dec 3 2026"). It is built into the app (with bin2s) only when it is built with devkitPro's curl, so HTTPS connections (online lyrics) can be verified. It is covered by the Mozilla Public License 2.0, like the data it comes from. Update it by downloading a newer copy from that page.
