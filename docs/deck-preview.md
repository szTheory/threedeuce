# Threedeuce authored preview on a Steam Deck

This is a local preview of the authored diagnostic guest on a Steam Deck. It is
not a general Opera emulator, a retail-game compatibility claim, or a release.
The package carries no firmware.

`threedeuce-libretro-linux-x86_64.tar.gz` holds exactly seven members: the
`threedeuce_libretro.so` core, its `threedeuce_libretro.info` core info, the
authored `threedeuce-diagnostic.td3diag` fixture, the `threedeuce-deck.sh`
launch script, the `es_systems.threedeuce.xml` ES-DE entry, the package install
note (the source checkout's `docs/libretro-preview.md`) as `INSTALL.md`, and a
`SHA256SUMS` manifest over the other six. This runbook is separate and is not
inside the archive.

## Rules

- Authored diagnostic only. Never publish, tag or upload the package.
- Never put a firmware or BIOS file anywhere in this procedure. If anything
  asks for one, stop.
- The shipped helper and the launch path it installs have no stock opt-in, and
  the helper unsets `THREEDEUCE_PREVIEW_STOCK` on every run. The owner's own
  local stock launch is a separate act, described in the marked section below;
  it is never part of the authored procedure or a report.
- Keep absolute paths, user names, machine names and pasted frontend logs out of
  any report. Use the template at the end.

## Observed on a Steam Deck

On 2026-12-17 the owner's Deck session reported that the exact kit and package
checksums matched, and that the diagnostic launched from the
**Threedeuce Diagnostic Preview** entry in ES-DE on SteamOS 3.9.8 with
RetroArch Flatpak 1.22.2. Holding physical Xbox B turned the startup mark red
and played an audible tone, the FPS overlay read 60.03, and View + Menu returned
cleanly to ES-DE. The live log confirmed the installed core, the authored
diagnostic and a clean unload.

This covers the authored diagnostic on that setup only. RetroPad A stays the
logical input; Xbox B is the physical button that worked there. The ES-DE
install kind and version were not recorded. The 2026-12-17 session observed the
retired play fixture, not the reaction game. Stock firmware is not observed
here; the owner-local form is described in the marked section below.

## The three questions

1. `Is a Deck available, and when?` — answered, 2026-12-17.
2. `Which RetroArch and ES-DE installs?` — RetroArch is the Flatpak at 1.22.2.
   ES-DE is present with the custom entry shown; its install kind and version
   were not recorded.
3. `How do files move?` — the owner's own method through their transfer session,
   not recorded.

## Get the package onto the Deck

Copy the archive and its `receipt.json` to the Deck with the owner's own copy
method, for example into `~/threedeuce-package/`. Then:

```sh
cd ~/threedeuce-package
sha256sum threedeuce-libretro-linux-x86_64.tar.gz
```

Compare the printed digest with the receipt's `artifact_sha256`. Refuse to
install if they differ. No digest number is repeated here, because it changes
when the package is requalified.

```sh
mkdir -p package
tar xzf threedeuce-libretro-linux-x86_64.tar.gz -C package
ls package                              # exactly seven members
(cd package && sha256sum -c SHA256SUMS) # six "OK" lines
```

## Detect what is installed

Read-only; prints install kinds and yes/no answers, never paths:

```sh
sh package/threedeuce-deck.sh detect
```

| Output | Install kind | Core goes in |
| --- | --- | --- |
| `retroarch-flatpak: yes` (also the EmuDeck case) | Flatpak RetroArch | `~/.var/app/org.libretro.RetroArch/config/retroarch/cores/` |
| `retroarch-native-on-path: yes` | distro/native RetroArch | `~/.config/retroarch/cores/` |
| `retroarch-appimage: yes` | AppImage RetroArch | `~/.config/retroarch/cores/` |
| all `no` | none | install RetroArch first (Discover, or Flatpak `org.libretro.RetroArch`), then rerun detect |

## Install

```sh
sh package/threedeuce-deck.sh install
```

It refuses (exit 2, path-free message) unless the manifest verifies and the
packaged content is a `.td3diag` file of exactly 524288 bytes. The helper checks
only the name and size, not the bytes; the core compares the loaded image with
the authored fixture and refuses any other image at load. It copies:

- the core to the detected core directory;
- the core info, the content and the ES-DE entry to `~/.local/share/threedeuce/`;
- itself to `~/.local/bin/threedeuce-launch`;
- a content copy to `~/Emulation/roms/threedeuce/` when that layout exists, else
  `~/ROMs/threedeuce/`.

Override the core directory with `THREEDEUCE_CORE_DIR=<dir>` when detect shows
an unusual install. Install records the directory it chose, and the installed
launcher reads that record, so the override need not be repeated at launch.

## Launch from the command line

Do this first; it needs no ES-DE:

```sh
sh ~/.local/bin/threedeuce-launch launch
```

`launch` takes the content path first. To pass extra RetroArch arguments, give
the content path before them, for example `--verbose`:

```sh
sh ~/.local/bin/threedeuce-launch launch ~/.local/share/threedeuce/threedeuce-diagnostic.td3diag --verbose
```

## Add it to ES-DE

ES-DE reads `~/ES-DE/custom_systems/es_systems.xml`. Only the systems to add or
change go in it, and commands may start with `~/`.

1. If detect says `esde-custom-systems-file: no`, copy the packaged
   `es_systems.threedeuce.xml` to `~/ES-DE/custom_systems/es_systems.xml`
   (`mkdir -p ~/ES-DE/custom_systems` first).
2. If it says `yes` (EmuDeck may manage the file), do not overwrite it. Make a
   backup copy, then paste only the `<system>` block into the existing
   `<systemList>`.
3. Restart ES-DE. The **Threedeuce Diagnostic Preview** system appears when
   `<roms-dir>/threedeuce/` holds a `.td3diag` file; ES-DE hides systems with no
   games. If ES-DE's ROM directory is elsewhere (an SD card, say), copy the
   `.td3diag` file into `<that directory>/threedeuce/` by hand.

If ES-DE is the Flatpak (`esde-flatpak: yes` from detect), its custom-systems
directory lives under that Flatpak's own configuration tree rather than
`~/ES-DE/`. The exact Flatpak path was not verified here; check ES-DE's
documentation for the current location. A Flatpak ES-DE may also be unable to
run a host `~/.local/bin` script, because the sandbox does not see the host's
home executables. If the entry does not launch, use the command-line launch
shown above, which needs no ES-DE.

The entry the package carries, quoted from `es_systems.threedeuce.xml`:

```xml
<?xml version="1.0"?>
<!-- Threedeuce authored preview. Merge the <system> block into an existing
     ~/ES-DE/custom_systems/es_systems.xml if one exists (EmuDeck may manage it);
     otherwise this file can be used as is. -->
<systemList>
  <system>
    <name>threedeuce</name>
    <fullname>Threedeuce Diagnostic Preview</fullname>
    <path>%ROMPATH%/threedeuce</path>
    <extension>.td3diag .TD3DIAG</extension>
    <command label="Threedeuce authored preview">~/.local/bin/threedeuce-launch launch %ROM%</command>
    <theme>threedeuce</theme>
  </system>
</systemList>
```

It runs the installed launcher, so ES-DE needs no find rule for the core.

## What to expect

- The RetroArch window opens with Threedeuce loaded and no error message.
- A black picture with a 32×32 marker at the centre, the score at the top left
  and the streak at the top right.
- The marker is blue while idle and amber when a press window opens; pressing
  physical Xbox B (RetroPad A; keyboard X in a desktop preview) while amber is a
  green hit with a rising cue, and a missed window is a red miss with a falling
  cue.
- Holding Xbox B for about half a second while the marker is blue restarts to
  blue with score 0; a hold needs at least one prior hit or miss.
- Pacing is about 60 FPS; the overlay on the observed setup read 60.03.
- View + Menu returns cleanly to ES-DE.

## Compatibility

The core needs no symbol version above `GLIBC_2.14`, and its only needed library
is `libc.so.6`. The container's ceiling assertion accepts up to `GLIBC_2.17`,
above the core's requirement. `detect` prints the Deck's own glibc, so compare
that line rather than assuming.

## Report template

```
Threedeuce authored preview, Deck report
date:
package digest matched the receipt: yes/no
detect output: <paste>                    (kinds and yes/no only)
install kind used: flatpak / native / override  (an AppImage setup is recorded as native)
install result: ok / refused (message):
command-line launch: opened / did not open (message, no paths):
ES-DE entry: shown / not shown / launched / not tried
picture: black picture, 32×32 marker at the centre, score top left, streak top right? yes/no/not observed
pad: press on amber is a green hit with a rising cue; a missed window is a red miss with a falling cue? yes/no/not observed     (which physical button)
restart: hold A while blue after at least one prior hit or miss returns to blue and score 0? yes/no/not observed
FPS: <number or not observed>
exit: clean / hung / not observed
stock attempt (optional)
boot logo seen: yes/no
start line seen: yes/no
first-stop reason word:
picture held: yes/no
controls available: menu + exit / menu only / exit only / neither
exit: clean / hung / not observed
FPS: <number or not observed>
anything else:
```

## Stock firmware (owner, local)

This section is the owner's own local act. It is not part of the package or the
authored procedure, and agents and scripts must not run it unattended. The
Opera firmware is the owner's own file and stays on the owner's storage, never
in this package, these steps, any report or any chat.

The core takes exactly a 1 MiB image only when `THREEDEUCE_PREVIEW_STOCK` is set
to `1` for that launch. This recipe invokes the frontend directly; it never goes
through the shipped helper, which unsets the opt-in and refuses non-authored
content.

The per-launch form is the default. For the Flatpak install kind, pass the
opt-in into the one launch with `--env`:

```sh
flatpak run --env=THREEDEUCE_PREVIEW_STOCK=1 org.libretro.RetroArch \
  -L <core-dir>/threedeuce_libretro.so <firmware-image>
```

For the native and AppImage install kinds, set the variable as a shell prefix
for the one launch:

```sh
THREEDEUCE_PREVIEW_STOCK=1 retroarch \
  -L <core-dir>/threedeuce_libretro.so <firmware-image>
```

The session form exports the opt-in and then unsets it afterwards:

```sh
export THREEDEUCE_PREVIEW_STOCK=1
flatpak run org.libretro.RetroArch -L <core-dir>/threedeuce_libretro.so <firmware-image>
unset THREEDEUCE_PREVIEW_STOCK
```

A successful admission prints the fixed start line:

```
THREEDEUCE_STOCK admitted size=1048576
```

The first guest stop prints one path-free diagnostic:

```
THREEDEUCE_STOP reason=... stage=... tick=...
```

Expect the firmware's one 240-line picture, held after the first unsupported
access, with no sound from then on. Use `~/`, `%ROMPATH%` or an angle-bracket
placeholder for every path; never an absolute home path.

## Uninstall

```sh
rm -f ~/.var/app/org.libretro.RetroArch/config/retroarch/cores/threedeuce_libretro.so \
      ~/.config/retroarch/cores/threedeuce_libretro.so ~/.local/bin/threedeuce-launch
rm -rf ~/.local/share/threedeuce ~/Emulation/roms/threedeuce ~/ROMs/threedeuce
```

Remove the `<system>` block from the ES-DE custom systems file by hand.
