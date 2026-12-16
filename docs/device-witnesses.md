# Phase 2 device witnesses

The source-only witnesses run authored reset guests through the shared machine core. They establish guest progress, memory/device results, and synchronous video/PCM callback contents. They do not establish a frontend launch, physical playback, hardware timing, or OEM compatibility.

## Replay and export

```sh
tools/check.sh --boot-quick
tools/check.sh --boot-trace-check
tools/check.sh --play-quick
tools/check.sh --sector-quick
tools/check.sh
tools/check.sh --write-play-fixture /tmp/threedeuce-play.bin
tools/check.sh --write-sector-fixture /tmp/threedeuce-sector.bin
```

The default gate runs strict C11 builds, boot/play/sector witnesses, trace smoke, static analysis, AddressSanitizer, UndefinedBehaviorSanitizer, and public-tree checks. Both fixtures are raw 524288-byte source-generated images; exports are disposable.

## Interactive guest

`fixtures/play_image.h` is an original Threedeuce reset guest. C code zero-fills a sparse big-endian word table; no assembler is needed at build/export time. No firmware or third-party guest code is included. Two exports were byte-identical:

| Fixture | Size | SHA-256 |
| --- | ---: | --- |
| Interactive guest | 524288 bytes | `7ac6ca92a891154dbe3ce46ce2ae801e0431b7a1fdbb71abd940b74ad8b3b837` |
| Sector guest | 524288 bytes | `ef87bce0aa2700cc26d1099ab2305aea59d1fd5df853d751cb393a6228137843` |

The initial frame callback arrives at work tick `208542`. It is 320×240 opaque `0xFFRRGGBB`; the blue rectangle covers `(x=0..31,y=0)`, while `(32,0)` and `(0,1)` are black. The guest writes one VDL entry at `0x00200000`, linear RGB555 pixels at `0x00201000`, and its start pointer through modeled MADAM register `0x03300580`.

The modeled Player Bus destination and length registers are `0x03300570` and `0x03300574`. Each field transfer requires an explicit aligned DRAM destination and four-byte length. Idle is `80 00 00 00`; logical A is `81 00 00 00`. The guest packet begins at DRAM `0x1000`, with a canary at `0x1004`. Host input only updates pending state; field latch precedes scanout, and guest reaction occurs on subsequent instructions.

A provisional 12.5 MHz work clock with NTSC field rate `60000/1001` gives the first three callback ticks `208542`, `417084`, and `625625`. With A set after tick `300000`, the second field scanout is still blue, the latched packet changes at `417084`, and guest code turns the marker red by tick `625625`.

The supported one-entry VDL requires control `0x00258200`, an absolute self-link, current/previous overrides, and display payload `0xc0000000`. It validates the complete 20-byte entry and full 153600-byte bitmap span inside 1 MiB VRAM. RGB555 channels expand by repeating their top three bits. Linear rows and this color conversion are preview approximations; general lists, CLUT modes, cels, and line modes are unsupported. Disabled DMA or a bitmap span crossing the VRAM end suppresses the frame callback.

The guest DSP program is written through modeled N memory at `0x03301800`; a modeled CPU coefficient aperture starts at `0x03301c00`, with sample counter at `0x03301c04`. A bounded decoder extracts direct `MOVE` destination/source fields, reads EI values `0x23`/`0x22` in the guest's right-first operand order, and requires `SLEEP` before emitting to DACs `0x3fe` and `0x3ff`. The CPU aperture/counter are modeling choices; references establish the DSPP/DAC concepts but not this CPU-facing map. Each 44.1 kHz boundary restarts the bounded program as a SLEEP wake/reset approximation. Invalid/truncated programs produce silence and `MACHINE_DSP_INVALID`.

Held A produces a signed 16-bit stereo 44.1 kHz callback cue. The first nonzero pair `(4096,-2048)` is at tick `417234`; after the initial opposite-polarity pair at `417518`, polarity changes in blocks of 32 DSP samples via the guest's sample-count bit-5 test. The full square-wave period is 64 samples, about 689 Hz. The cue lasts exactly 2572 sample pairs (about 58.3 ms), with the last nonzero pair at tick `1145976`; following pairs are silent while A remains held. Tests pin representative block boundaries, exact duration, and post-cue silence. They also cover idle replay, pre-latch pulse, omitted/out-of-range DMA, reset, split budgets, two isolated machines, disabled/out-of-range VDL, and a second-MOVE mutation that cannot leak partial output.

## Sector guest

`fixtures/sector_image.h` is an original reset guest that selects modeled XBus device zero at `0x03400500`, then writes `10 00 00 01 01 00 01` to the modeled FIFO aperture `0x03400580`: READ, 24-bit LBA 1 in wire order, LBA selector 1, count one. It programs MADAM XBus DMA address/byte length at `0x03300540`/`0x03300544`, polls CLIO `0x03400040`, reads the destination into its success marker, and acknowledges bit `0x20000000` at `0x03400044`.

The provider has three cooked 2048-byte sectors: LBA 0 ascending bytes, LBA 1 the independent repeating pattern `12 a7 3c e1 55 09 c2 6d 80 4b f6 2a 91 37 d8 5e`, LBA 2 descending bytes. The guest transfers LBA 1 to aligned DRAM `0x2000`; the test checks all bytes and guards at `0x1ffc` and `0x2800`. Markers start at `0x1800`.

Media admission accepts a nonzero whole-sector extent with at most `2^24` sectors and a caller-owned synchronous provider. The provider receives a checked LBA and private 2048-byte scratch span; it must not retain scratch or re-enter the machine. The machine copies only a full successful response, then raises CLIO completion. Reset clears transient command/DMA/deadline/IRQ state but retains the attachment. Invalid attachment preserves current media and guest tick.

The preview XBus poll word at `0x03400540` exposes the modeled sector state, with busy value 3 and completion value 4. Byte reads use the same big-endian word, so both the full word and the least significant byte report the same state. The guest regression checks these values before and after the scheduled copy.

The bounded model accepts only device zero and this seven-byte one-sector READ. XBus select/FIFO/status locations are modeled apertures; status at `0x03400540` reports local sector outcome, while the CLIO bit is the guest-visible success signal. Length is bytes. Completion occurs at the 17th work boundary after the DMA length store, 16 additional committed-work boundaries; this is deterministic preview timing, not measured drive latency.

Tests distinguish incomplete, malformed, out-of-track, invalid DMA, in-flight, complete, short-provider, and provider-failure outcomes. They check missing fresh address/length, zero address only when explicitly written, untouched RAM after failed scratch writes, and success→ack→reselect→command without fresh DMA. The latter cannot call the provider, reuse the old destination, or retain a stale IRQ.

## References, limits, and handoff

Design references: [Panasonic US FZ-1 technical guide](https://3dodev.com/_media/documentation/manuals/panasonic_fz-1_-_technical_guide_us.pdf), [Opera memory map](https://3dodev.com/documentation/hardware/opera/memory_mappings), [Player Bus notes](https://3dodev.com/documentation/hardware/opera/pbus), [Portfolio custom VDL documentation](https://3dodev.com/documentation/development/opera/pf25/ppgfldr/ggsfldr/gpgfldr/creating_a_custom_vdl), [display-list patent](https://3dodev.com/_media/documentation/patents/pat5502462_-_display_list_management_mechanism_for_real-time_control_of_by-the-line_modifiable_video_display_system.pdf), [DSPP description](https://3dodev.com/documentation/hardware/opera/dsp), [Portfolio audio guide](https://3dodev.com/documentation/development/opera/pf25/ppgfldr/mgsfldr/mpgfldr/audio_hardware), [XBus notes](https://3dodev.com/documentation/hardware/opera/xbus), and [CD-ROM command table](https://3dodev.com/documentation/hardware/opera/cdrom). The `0x03300580` VDL register is also corroborated by [3DOPlay MADAM dispatch](https://github.com/trapexit/3doplay/blob/master/Madam.cpp); that source was used only as a factual comparison and no code was copied.

The exact controller apertures, CPU EI aperture, local status encoding, transfer length semantics, one-entry VDL layout, RGB555 row layout, and work-to-device timing are approximations where references do not establish each detail. Guest callback evidence is not frontend launch or physical audio/video evidence.

The gate evidence covers a working tree based on Git HEAD `c898fa1bc33d286c0b7a6e05d2e6c20c87cc791e`, including local Phase 2 changes. Environment: Darwin arm64, Apple clang 21.0.1.1. The execution summary records the final integrated revision after review; this subtask does not create Git commits.

For Phase 3, export the same tested interactive fixture with `tools/check.sh --write-play-fixture OUTPUT` and load exactly 524288 bytes. Startup is the blue rectangle at tick `208542`. Set A after tick `300000`; packet bytes become `81 00 00 00` at `417084`, guest state changes, and the rectangle is red by `625625`; the finite stereo callback cue follows the exact values above. These are source-level milestones until a native adapter and frontend run them.
