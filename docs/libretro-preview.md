# Threedeuce libretro preview

This is a local Linux x86-64 preview package for the authored diagnostic guest.
It is not a general Opera emulator or a retail-game compatibility claim. It
contains a distinct `threedeuce_libretro.so` core, matching core info, the
authored `td3diag` fixture, the `threedeuce-deck.sh` launch script, the
`es_systems.threedeuce.xml` ES-DE entry, these notes, and a SHA-256 manifest.

## Build and verify

From a full source checkout — the scripts named here live in the source
checkout and are not part of this package — qualify an exact committed
revision and retain the result only after the installed ABI and isolated
RetroArch launch pass:

```sh
tools/check.sh
tools/check-libretro-preview.sh --qualify HEAD .local/libretro-preview
tools/check-libretro-preview.sh --verify-package .local/libretro-preview
```

The qualifier builds from a clean `git archive` of the requested revision. On
this project's shared macOS host it uses the already-installed
`tacoshell-retroarch-check:f446c14a995f` Linux/amd64 image without pulling it;
on a suitable Linux x86-64 host it runs the worker locally. The runtime check
uses a fresh RetroArch config, task-local XDG and save paths, and virtual X. In
the container route the run is also network-isolated; on a native Linux host
the worker runs directly, with no container or network isolation claimed. The
package receipt records the tested revision and artifact digest and states
which route ran.
Replay the retained bytes with `--verify-package`; this checks the receipt
before extraction and does not rebuild the core.

For a manual local install, place `threedeuce_libretro.so` in RetroArch's Core
Directory and `threedeuce_libretro.info` in its Core Info Directory. Set those
in **Settings → Directory**; keep the matching filenames. Then use **Load
Core** to select Threedeuce and **Load Content** to select
`threedeuce-diagnostic.td3diag`. The game opens with a blue marker, score 0 at
the top left and streak 0 at the top right. Press RetroPad A when the marker
turns amber: a green marker is a hit, with a rising cue and a higher score and
streak; a red marker is a miss, with a falling cue and a streak reset. Hold A
for about half a second while the marker is blue, after at least one hit or miss,
to restart. The package contains the authored reaction game, not OEM firmware,
retail games, saves, or external assets.

The core can take exactly a 1 MiB image only when the owner sets a separate
local stock option that this package neither contains nor enables; the package
carries no firmware. After a guest stop the last good frame stays on screen with
no sound. The Deck runbook is a separate document in the source checkout, not
shipped in this package; it records the owner-local form.

## Steam Deck and ES-DE

The package is the whole install. Extract it, then run
`sh threedeuce-deck.sh detect`, which is read-only and prints install kinds and
yes/no answers without paths, and `sh threedeuce-deck.sh install`.

| Install kind | Core directory |
| --- | --- |
| Flatpak RetroArch (also the EmuDeck case) | `~/.var/app/org.libretro.RetroArch/config/retroarch/cores/` |
| distro/native RetroArch | `~/.config/retroarch/cores/` |
| AppImage RetroArch | `~/.config/retroarch/cores/` |

In the table `<core-dir>` is the row's core directory and `<roms-dir>` is the
frontend's ROM directory (on EmuDeck `~/Emulation/roms`, otherwise `~/ROMs` or
the configured path).

`install` writes the core to `<core-dir>`, the core info, the content and the
`es_systems.threedeuce.xml` entry to `~/.local/share/threedeuce/`, the launcher
to `~/.local/bin/threedeuce-launch`, and a content copy to
`<roms-dir>/threedeuce/`. Set `THREEDEUCE_CORE_DIR` to override `<core-dir>` for
an unusual install.

Launch from the command line with `sh ~/.local/bin/threedeuce-launch launch`.
`launch` takes the content path first; to pass extra RetroArch arguments such as
`--verbose`, give the content path before them, for example
`sh ~/.local/bin/threedeuce-launch launch ~/.local/share/threedeuce/threedeuce-diagnostic.td3diag --verbose`.
For ES-DE, merge the entry's `<system>` block into
`~/ES-DE/custom_systems/es_systems.xml` after making a backup, and never
overwrite an EmuDeck-managed file.

On the Deck setup the owner reported, a press of physical Xbox B (RetroPad A
logical; keyboard X in a desktop preview) when the marker turns amber is a green hit with a rising cue;
holding A while the marker is blue, after at least one hit or miss, restarts,
and the hold's starting press shows the early miss first. View + Menu returns to
ES-DE.

The package is authored-only: it carries no firmware, and the helper unsets
`THREEDEUCE_PREVIEW_STOCK` on every run. The helper checks only the `.td3diag`
suffix and the exact 524288-byte size of the content; the core compares the
loaded image with the authored fixture and refuses any other image at load. The
core's own gated stock option is documented separately in the note above and is
not exercised by this install.

## Included component provenance

| Component | Provenance | License and rights |
| --- | --- | --- |
| `libretro.h` used to build the core | RetroArch commit `69a4f0ea1e8aaf442ae4858f2e7f2b31a1776576`; SHA-256 `bd3398d29c3763d18617087020ff56b5450a48a63123403a4b674f8e79947acb` | The upstream header's MIT-style notice below applies to this header only. |
| `threedeuce-diagnostic.td3diag` | Generated from this repository's original `fixtures/game_image.h` (source-checkout context; neither the fixture header nor the generator script is in this package) by the source checkout's `tools/check.sh --write-game-fixture`; SHA-256 `2ec3ec563690fbacf934e10efb44a501571011262077d35111fefd68c4a679d2` | Authored Threedeuce reaction game; contains no OEM firmware, retail software, or third-party guest assets. |
| Core adapter, core info, and install notes | This repository | Threedeuce project source. The package is a local preview artifact, not a public release. |

The diagnostic is an original test program created for Threedeuce. Its known
pixels, controller response, and finite PCM cue are documented in
`docs/device-witnesses.md` in the source checkout, which is not shipped in this
package. The guest timing and display model are deterministic preview behavior,
not measured hardware accuracy.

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
