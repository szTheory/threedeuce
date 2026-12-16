# LibFuturo native consumer fit

## Tested package and environment

The probe built and ran against LibFuturo `0.2.0`, source revision
`267122b8bd8dad82707c10444bbf25eaa33f65a5`. The pinned public header blob is
`4f98144f43bf944c69897d741bb7e2f410276782`. The source consumer was built by
adding a fresh detached clone of that revision and linking
`libfuturo::libfuturo`. CMake explicitly disabled testing, web, Muhtari,
GabbaBoy, Cogmaster, and the experimental Nesturbator package options.

The normal FetchContent path fetched Nesturbator from its canonical origin and
the SDK verified clean source at
`2338608ab184f040620a30d17756f5e06a42d4e3`. Recovery was also forced in a
separate run with a temporary `git` wrapper on `PATH`. That wrapper rejected
only `clone` or `fetch` calls containing the exact canonical Nesturbator URL
and delegated every other Git command unchanged. The driver then used a fresh
`source-build-local` directory, cloned the adjacent pinned object into its
default `_deps/nesturbator-src` location, set its origin to the canonical URL,
and passed the SDK's clean checkout, origin, and revision checks. No global
Git configuration changed. The driver does not set
`FETCHCONTENT_SOURCE_DIR_NESTURBATOR`.

The tested target was Darwin arm64 with Apple Clang `21.0.0`
(`clang-2100.1.1.101`) and CMake `4.4.3`. The C11 consumer compiles with
`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Wstrict-prototypes -Werror`.
The runtime build ID reported by both routes was
`sha256:7266460a34387b92c6e1950af33a49f49069e093e4f530e367c8f024b80e9e80`.

For the combined run, the installed public header matched the pinned source
byte for byte. The installed package config and linked archives had these
SHA-256 digests:

| Installed artifact | Direct-fetch run | Forced-fallback run |
| --- | --- | --- |
| `include/libfuturo/libfuturo.h` | `f02dfea378c724a1ba752ec262604d2c937cb6140f155889e5314dcc18d4bc9c` | `f02dfea378c724a1ba752ec262604d2c937cb6140f155889e5314dcc18d4bc9c` |
| `lib/cmake/libfuturo/libfuturoConfig.cmake` | `0c30ea1fd5462fb130fffa54b95b46b9c6c6a61aa8ec717cef7c447dd640d21e` | `0c30ea1fd5462fb130fffa54b95b46b9c6c6a61aa8ec717cef7c447dd640d21e` |
| `lib/liblibfuturo.a` | `6fbdc82de265cd49a5a753bc91e2baad6914be61ac157e8684144dcf0bd3800b` | `0a0a6b3b24f267291ae98ce63792f2d164179ce3b8cc3411ab1339b4b62a9de8` |
| `lib/libnesturbator.a` | `38b5d508991e6bed15df0da60e1f8334455fcae66039888e13be58a3437a4cef` | `39d86443a33e5387a96860a0270c26be2581a0276862c4b83aa5a6026322d859` |

The temporary install retained the LibFuturo and Nesturbator license files.
No shared prefix or neighboring checkout was written.

## Route results

The source route passed with:

```sh
tools/probe-libfuturo.sh --checkout ../libfuturo --source-only
```

The combined source and installed-package route passed with:

```sh
tools/probe-libfuturo.sh --checkout ../libfuturo
```

The combined route installed the source build into a fresh temporary prefix,
then moved the complete prefix and confirmed that the original location was
absent. A fresh consumer build used
`find_package(libfuturo 0.2.0 EXACT CONFIG REQUIRED ...)` with default package
search paths disabled and `libfuturo::libfuturo` as its only direct SDK link.
The imported LibFuturo and Nesturbator headers and archives resolved inside
the moved prefix. CMake's compile-command record and link command contained
the moved include directory and both moved archives, with no source-build or
pre-move path references. The package's original license files remained in the
temporary install.

The successful recovery path was exercised with this process-local fetch
failure control; the command used the ordinary optional local checkout and a
temporary Git wrapper that failed only the pinned upstream fetch:

```sh
PATH="$TASK_GIT_WRAPPER:$PATH" \
  tools/probe-libfuturo.sh --checkout ../libfuturo \
    --nesturbator-checkout ../nesturbator
```

`TASK_GIT_WRAPPER` was task-owned, rejected only `clone` or `fetch` with the
exact canonical Nesturbator URL, and delegated other Git commands. This run
reported `dependency=disconnected-local-clone`; the normal combined run
reported `dependency=origin-fetch`. Both source and installed consumers
passed and produced identical reports.

The same consumer report, including its runtime build ID, was byte-identical
for the source and relocated installed routes. Both wrong-expectation controls
also behaved as required: changing the expected first video byte or first PCM
sample made the probe exit with a path-free assertion failure.

## Public API observations

| Contract area | Tested result |
| --- | --- |
| Profile and capabilities | `synthetic-v1` queried as core `synthetic`, API revision 1, behavior revision 1. Logical input, bounded execution, Gray8 video, audio, and in-memory media copy are supported. Snapshot, hardware video, and concurrent use return `LF_UNSUPPORTED`. |
| Missing Opera profile | Querying `threedeuce-fz1-ntsc-v1` returns `LF_INVALID_ARGUMENT`; this is distinct from the successful synthetic control. |
| Input | Input mask `3` supports A (`1`) and B (`2`). `lf_set_input` updates pending buttons; positive work samples the pending mask once at advance start. Zero work does not sample input. |
| Work and time | `max_work_units=4`, `max_guest_units=8`, atomic quantum `1`, overshoot `0`, and time unit `LF_TIME_SYNTHETIC_STEP`. A five-unit request is rejected with `LF_LIMIT_EXCEEDED` before output or progress changes; a following one-unit call still samples the pending A input. |
| Video | Gray8 is 2 × 2, one byte per pixel, with minimum stride 2. Capacity 3 for the packed four-byte image returns `LF_BUFFER_TOO_SMALL` without writes or progress. |
| Audio | Native signed-16 mono at 8000/1 Hz, maximum 8 scalar values per call. A one-value destination for one work unit returns `LF_BUFFER_TOO_SMALL` without writes or progress. |
| Synthetic output | After idle work 1: pixels `[1,1,0,2]`, PCM `[16,-16]`. After A and work 2: pixels `[3,5,1,8]`, PCM `[48,-48,80,-80]`. The reported capacities and output metadata agree with those results. |
| Media | The loaded `LFT1` test signature exposes a four-byte `synthetic-media-v1` slot. Copy returns caller-owned bytes. Import succeeds after load and before positive work, does not increment guest generation, and is rejected after positive work. |
| Ownership | The consumer successfully loads, advances, copies media, and destroys the instance; `lf_destroy` clears the owning handle, and destroying the null owner is a no-op. |

## Gaps for the Opera machine

**Firmware admission is absent.** The public `lf_load_request` contains a
borrowed `content_data` span, its byte length, and a configuration ID. It has
no independent firmware span, firmware requirement, or firmware identity.
The Threedeuce machine currently has a typed firmware admission result and
owns an accepted 512 KiB copy. An adapter cannot pass or verify that firmware
through this SDK request today.

**There is no sector-read operation.** The public functions include content
load plus `lf_copy_media` and `lf_import_media` for profile-defined persistent
media. They expose no LBA/sector request, immutable sector span, or bounded
read-provider callback. The four-byte synthetic slot is mutable persistent
media with guest generation tracking; it cannot answer optical drive reads
during guest execution or stand in for an authored track.

**Input sampling is not the same boundary.** LibFuturo samples one pending
button mask at the start of a positive `lf_advance` call and holds it across
that call's work. The Threedeuce witness latches a Player Bus packet at the
field boundary. A future profile could map one input packet to one field
advance if it defines that boundary explicitly; batching several fields
under one advance would not reproduce per-field sampling by itself.

**Work values need an Opera profile decision.** The synthetic profile's work
unit is an artificial deterministic step with small test limits. Threedeuce's
provisional machine clock counts attempted instructions, including the first
failed attempt, and is not host elapsed time or cycle-accurate timing. Both
can express bounded guest work, but the synthetic limits and step duration
must not be carried over as Opera guarantees. The Opera profile must choose
its unit, per-call and lifetime limits, atomic boundaries, and overshoot.

**Output buffers are describable, but the profile is too small for the
machine.** The API carries caller-owned video bytes, stride and capacity, plus
audio capacity in scalar `int16_t` channel values. Those are plausible
ownership and bounds fields for an adapter. The tested profile only returns a
2 × 2 Gray8 image and mono 8000 Hz audio. The Threedeuce witness produces a
guest-written VDL/VRAM scene and stereo PCM; an Opera profile still needs to
define its video representation, sample rate, channel layout, and per-field
output bounds. The adapter would also need to map the machine's output into
those declared buffers without treating synthetic metadata as hardware
behavior.

This evidence qualifies only the pinned source and installed package on the
tested Darwin arm64 toolchain. It proves neither real-core compatibility nor
OEM firmware rights, retail game support, a stable binary ABI, or frontend
launch/play behavior. The disposable probe remains outside Threedeuce's
canonical source gate and does not modify either emulator or SDK source.
