# Threedeuce libretro preview

This is a local Linux x86-64 preview package for the authored diagnostic guest.
It is not a general Opera emulator or a retail-game compatibility claim. It
contains a distinct `threedeuce_libretro.so` core, matching core info, the
authored `td3diag` fixture, these notes, and a SHA-256 manifest.

## Build and verify

From a full source checkout, qualify an exact committed revision and retain the
result only after the installed ABI and isolated RetroArch launch pass:

```sh
tools/check.sh
tools/check-libretro-preview.sh --qualify HEAD .local/libretro-preview
tools/check-libretro-preview.sh --verify-package .local/libretro-preview
```

The qualifier builds from a clean `git archive` of the requested revision. On
this project's shared macOS host it uses the already-installed
`tacoshell-retroarch-check:f446c14a995f` Linux/amd64 image without pulling it;
on a suitable Linux x86-64 host it runs the worker locally. The runtime check
uses a fresh RetroArch config, task-local XDG and save paths, virtual X, and no
network. The package receipt records the tested revision and artifact digest.
Replay the retained bytes with `--verify-package`; this checks the receipt
before extraction and does not rebuild the core.

For a manual local install, place `threedeuce_libretro.so` in RetroArch's Core
Directory and `threedeuce_libretro.info` in its Core Info Directory. Set those
in **Settings → Directory**; keep the matching filenames. Then use **Load
Core** to select Threedeuce and **Load Content** to select
`threedeuce-diagnostic.td3diag`. The guest displays its blue startup marker.
Press RetroPad A to make the marker red and play a short stereo cue. The
package contains the authored reset guest, not OEM firmware, retail games,
saves, or external assets.

The core takes a 1 MiB image only when `THREEDEUCE_PREVIEW_STOCK=1` is set, and
the package never contains one. After a guest stop the last good frame stays on
screen with no sound. The source checkout's stock option is documented in
`README.md`.

## Included component provenance

| Component | Provenance | License and rights |
| --- | --- | --- |
| `libretro.h` used to build the core | RetroArch commit `69a4f0ea1e8aaf442ae4858f2e7f2b31a1776576`; SHA-256 `bd3398d29c3763d18617087020ff56b5450a48a63123403a4b674f8e79947acb` | The upstream header's MIT-style notice below applies to this header only. |
| `threedeuce-diagnostic.td3diag` | Generated from this repository's original `fixtures/play_image.h` by `tools/check.sh --write-play-fixture`; SHA-256 `8ced648b2c86cabd4af36274044173815cf0843514684ad4cbeaf08a0ac35ca9` | Authored Threedeuce reset guest; contains no OEM firmware, retail software, or third-party guest assets. |
| Core adapter, core info, and install notes | This repository | Threedeuce project source. The package is a local preview artifact, not a public release. |

The diagnostic is an original test program created for Threedeuce. Its known
pixels, controller response, and finite PCM cue are documented in
`docs/device-witnesses.md` in the source checkout. The guest timing and display
model are deterministic preview behavior, not measured hardware accuracy.

## Upstream header notice

The following notice is reproduced from `libretro.h` and applies only to that
header:

> Copyright (C) 2010-2024 The RetroArch team
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to
> deal in the Software without restriction, including without limitation the
> rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
> sell copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in
> all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
> FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
> IN THE SOFTWARE.

## Verification scope

The automated evidence covers installed ABI observations for the authored
fixture and an actual isolated RetroArch startup under virtual X. It does not
cover Steam Deck, ES-DE, physical controls, speakers, display presentation,
return-to-launcher behavior, or public distribution. Those remain unverified.
