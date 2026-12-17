# Threedeuce

A new emulator project for the original 3DO Interactive Multiplayer.

See the [maintainer workflow](docs/maintainer-workflow.md) for the source gate.

## Try the preview on macOS

From a source checkout, with clang (the command line tools) and RetroArch
installed in an Applications folder:

```sh
tools/try-preview.sh
```

You should see a black screen with a blue 32x1 mark at the top left. Holding
RetroPad A (keyboard X by default) turns the mark red and plays a short stereo
sound. To use a RetroArch installed elsewhere, set `THREEDEUCE_RETROARCH` to its
program. Extra arguments go to RetroArch. Relative paths, in the variable or
the arguments, start from the directory you run the command in.

The build output stays in the ignored `.local/try` directory, and compiler
messages go to `.local/try/build.log`. This runs the authored diagnostic only
and never reads firmware.
