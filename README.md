# Threedeuce

A new emulator project for the original 3DO Interactive Multiplayer.

See the [maintainer workflow](docs/maintainer-workflow.md) for the source gate.

## Try the preview on macOS

From a source checkout, with clang (the command line tools) and RetroArch
installed in an Applications folder:

```sh
tools/try-preview.sh
```

The game opens with a blue marker and 0 and 0: the number at the top left is
your score and the number at the top right is your streak. Press RetroPad A
(keyboard X by default) when the marker turns amber. A green marker is a hit:
the score and streak increase and a rising cue plays. A red marker is a miss:
the streak returns to 0 and a falling cue plays. To restart, hold A for about
half a second while the marker is blue after at least one hit or miss; the score
and streak return to 0 with no confirmation. To use a RetroArch installed elsewhere, set `THREEDEUCE_RETROARCH`
to its program. Extra arguments go to RetroArch. Relative paths, in the variable
or the arguments, start from the directory you run the command in.

The build output stays in the ignored `.local/try` directory, and compiler
messages go to `.local/try/build.log`. Without `--stock` this runs the authored
diagnostic only and never reads firmware.

### Your own firmware image

Copy `.env.example` to the ignored `.env`, set `THREEDEUCE_FZ1_IMAGE` to your
own 1 MiB firmware image, and run:

```sh
tools/try-preview.sh --stock
```

The preview shows what the firmware puts in one 240-line picture and holds it
after the first unsupported access, with no sound from then on. It reads no
disc. Expect a still picture, not a working console: in one run watched on
macOS, the boot logo was seen. Close RetroArch to end the command. Its output
is in `.local/try/stock.log`; keep that file private.

Each such launch takes one of the recorded runs granted by
`tools/stock-allowance` and refuses uncommitted source changes.
`tools/try-preview.sh --stock --owner` takes no run and skips that check. It is
for a person only: agents and scripts must never pass `--owner`. The script does
not enforce this.

On a Steam Deck, the owner-local form is the marked stock section of
`docs/deck-preview.md`; the macOS `--stock` command above is the host-only path.
