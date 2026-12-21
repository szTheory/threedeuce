# Phase 2 device witnesses

The source-only witnesses run authored reset guests through the shared machine core. They establish guest progress, memory/device results, and synchronous video/PCM callback contents. They do not establish a frontend launch, physical playback, hardware timing, or OEM compatibility.

## Replay and export

```sh
tools/check.sh --boot-quick
tools/check.sh --boot-trace-check
tools/check.sh --play-quick
tools/check.sh --game-quick
tools/check.sh --second-quick
tools/check.sh --sector-quick
tools/check.sh
tools/check.sh --write-play-fixture /tmp/threedeuce-play.bin
tools/check.sh --write-game-fixture /tmp/threedeuce-game.bin
tools/check.sh --write-second-fixture /tmp/threedeuce-second.bin
tools/check.sh --write-sector-fixture /tmp/threedeuce-sector.bin
```

The default gate runs strict C11 builds, boot/play/game/second/sector witnesses, trace smoke, static analysis, AddressSanitizer, UndefinedBehaviorSanitizer, and public-tree checks. The boot, play, game, second and sector fixtures are raw 524288-byte source-generated images; the stock stand-in is a separate 1 MiB extent written only by `--write-stock-fixture` for the deck and try stock controls; exports are disposable.

## Interactive guest

`fixtures/play_image.h` is an original Threedeuce reset guest. C code zero-fills a sparse big-endian word table; no assembler is needed at build/export time. No firmware or third-party guest code is included. It and `tests/play_witness.c` remain a test-only artifact: the preview no longer admits the play fixture. Two builds of the same fixture are byte-identical; the exported fixtures are:

| Fixture | Size | SHA-256 |
| --- | ---: | --- |
| Game guest | 524288 bytes | `2ec3ec563690fbacf934e10efb44a501571011262077d35111fefd68c4a679d2` |
| Second guest | 524288 bytes | `5f8d06a184d49aaa9a2023dc2cc6177a62a57f087b0fe40300bdb8f271a21681` |
| Interactive guest | 524288 bytes | `8ced648b2c86cabd4af36274044173815cf0843514684ad4cbeaf08a0ac35ca9` |
| Sector guest | 524288 bytes | `ef87bce0aa2700cc26d1099ab2305aea59d1fd5df853d751cb393a6228137843` |

The initial frame callback arrives at work tick `208542`. It is 320×240 opaque `0xFFRRGGBB`; the blue rectangle covers `(x=0..31,y=0)`, while `(32,0)` and `(0,1)` are black. The guest writes one VDL entry at `0x00200000`, a line-pair RGB555 bitmap at `0x00201000`, and its start pointer through modeled MADAM register `0x03300580`.

The modeled Player Bus destination and length registers are `0x03300570` and `0x03300574`. Each field transfer requires an explicit aligned DRAM destination and four-byte length. Idle is `80 00 00 00`; logical A is `81 00 00 00`. The guest packet begins at DRAM `0x1000`, with a canary at `0x1004`. Host input only updates pending state; field latch precedes scanout, and guest reaction occurs on subsequent instructions.

A provisional 12.5 MHz work clock with NTSC field rate `60000/1001` gives the first three callback ticks `208542`, `417084`, and `625625`. With A set after tick `300000`, the second field scanout is still blue, the latched packet changes at `417084`, and guest code turns the marker red by tick `625625`.

Scanout walks the display list from that pointer on every field once the guest has written it; before that a field has no frame and no refusal. It follows absolute links through at most four entries, each a four-word header (control, current, previous, next) and at most 34 following words, all inside the 1 MiB VRAM. Entries without video DMA add no lines. The first entry with video DMA must load the current address, cover exactly 240 lines, repeat the current address as the previous one when it loads the previous address (otherwise that word is not read) and name a word-aligned bitmap of 153600 bytes inside VRAM; its link is not read. Any other control bit (the relative link among them), a fifth entry, or a cyclic list yields no frame callback and a named refusal code. The diagnostic uses control `0x002182f0`, an absolute self-link and display word `0xc0000000`.

The bitmap is read as line pairs: two lines share a 1280-byte row, and pixel `(x, y)` is the halfword at `(y / 2) * 1280 + x * 4 + (y % 2) * 2`. Each field starts from a colour table that repeats the top three bits of each 5-bit value; colour words with a clear top bit replace entries, and their channel selector bits must be zero. Words with both top bits set, the background and display control words, are accepted and ignored; words beginning `10` are refused. The display enable bits are not read. The layout, the table and the ignored words are documented approximations of the public descriptions; relative links, several video entries, other widths and modes, background colour and cels are unsupported.

The guest DSP program is written through modeled N memory at `0x03301800`; a modeled CPU coefficient aperture starts at `0x03301c00`, with sample counter at `0x03301c04`. A bounded decoder extracts direct `MOVE` destination/source fields, reads EI values `0x23`/`0x22` in the guest's right-first operand order, and requires `SLEEP` before emitting to DACs `0x3fe` and `0x3ff`. The CPU aperture/counter are modeling choices; references establish the DSPP/DAC concepts but not this CPU-facing map. Each 44.1 kHz boundary restarts the bounded program as a SLEEP wake/reset approximation. Invalid/truncated programs produce silence and `MACHINE_DSP_INVALID`.

Held A produces a signed 16-bit stereo 44.1 kHz callback cue. The first nonzero pair `(4096,-2048)` is at tick `417234`; after the initial opposite-polarity pair at `417518`, polarity changes in blocks of 32 DSP samples via the guest's sample-count bit-5 test. The full square-wave period is 64 samples, about 689 Hz. The cue lasts exactly 2572 sample pairs (about 58.3 ms), with the last nonzero pair at tick `1145976`; following pairs are silent while A remains held. Tests pin representative block boundaries, exact duration, and post-cue silence. They also cover idle replay, pre-latch pulse, omitted/out-of-range DMA, reset, split budgets, two isolated machines, disabled/out-of-range VDL, and a second-MOVE mutation that cannot leak partial output.

## Game guest

`fixtures/game_image.h` is an original reaction game. It draws a 320×240 black screen with a 32×32 marker centred at `(160,120)` (`x=144..175`, `y=104..135`). Frame 1 at tick `208542` is idle blue with score 0 at the top left and streak 0 at the top right, and it is silent. The marker has four states: idle blue, prompt amber, hit green and miss red.

A press after the prompt appears scores once: the score and streak increase, the score saturating at 9999 and the streak at 99, and a 4000-pair rising cue plays. A press before the prompt, or an expired window with no press, is a miss: the streak returns to 0, the score is unchanged and a 4000-pair falling cue plays. The miss is the game's only error state and shows no text. The guest's only clocks are the machine's VCNT field parity and DSP sample counter, so no wall clock, floating point or instruction-count loop enters the game.

Holding A for 30 consecutive field latches while the marker is idle restarts the game to blue with score 0, streak 0 and silence; the restart counter word `0x00001110` increments. A restart requires a completed prior result, so a hold that begins from reset is an early miss rather than a restart. There is no confirmation; the cleared score is the confirmation.

`tools/check.sh --game-quick` replays a fixed input sequence on one machine advanced to each field boundary and on a second advanced in split budgets; the marker and background pixels, the score and streak fields, the state words and the PCM must match exactly at every checkpoint. Six one-word `put_word` mutations each remove one condition and produce their documented wrong outcome: no window check leaves the prompt amber past frame 61, no edge check re-misses a held A instead of idling, no rearm never updates the packet so a held A still sees prompts, no restart threshold keeps the score and leaves the counter 0, no miss cue leaves the miss silent, and no marker colour word stays blue at the prompt. The game fixture and its witness are test-only: the preview admits the second fixture instead. The host gate re-exports the game fixture and checks its digest against this source-only record.

## Second guest

`fixtures/second_image.h` is an original hold-and-release game. It draws a 320×240 black screen with a dim meter track at rows 119–121, a blue charge marker six pixels wide at `x = 64 + 6 * charge` and an amber target window eighteen pixels wide at `x = 64 + 6 * window`. The marker is drawn last, so it stays visible where it overlaps the window. Frame 1 at tick `208542` is READY with charge 0, window 16, score 0 at the top left and lives 3 at the top right, and it is silent.

The guest has five states: READY, CHARGING, HIT, MISS and RUN_OVER. Holding A charges the meter by one per field latch up to 31; the window moves one position per field latch and bounces at 0 and 29. A release inside the band, both edges included, is a hit: the score increments, lives are unchanged and a 4000-pair rising cue plays. A release outside the band is a miss: lives decrement and a 4000-pair falling cue plays. The third miss ends the run. Holding A for 30 consecutive field latches in RUN_OVER restarts with score 0, lives 3, charge 0 and window 16; a hold begun in any other state does not count.

The state words are `0x00001100` state, `0x00001104` score, `0x00001108` lives, `0x0000110c` charge, `0x00001110` window, `0x00001114` direction, `0x00001118` latched pressed state (the previous value is used for edge detection), `0x0000111c` result counter, `0x00001120` restart counter, `0x00001124` restart count, `0x00001128` cue count, `0x0000112c` cue phase and `0x00001130` cue kind. The marker is sampled at `(64 + 6 * charge + 2, 120)` and the window at `(64 + 6 * window + 2, 116)`.

`tools/check.sh --second-quick` replays a fixed input sequence on one machine advanced to each field boundary and on a second advanced in split budgets; the marker and window pixels, the score and lives fields, the inspected words and the PCM must match exactly at every checkpoint. The quick lane runs the first-frame, charge, no-press, window, hit, edge, miss, run-over, restart, restart-requires-run-over, held-charge, determinism and mutation controls. The full run adds the seeded score and lives digit states and the score cap. Nine one-word `put_word` mutations each remove one condition and produce their documented wrong outcome: no charge increment, no window motion, no hit comparison, no miss branch, no lives decrement, no restart threshold, no miss cue, no marker colour and no charge cap.

The second fixture is the admitted preview content: the macOS preview and the packaged core admit exactly these 524288 bytes and refuse a short or one-byte-changed image. The adapter proves `check_second_charge`, `check_second_hit`, `check_second_miss`, `check_second_lives_run_over`, `check_second_restart`, `check_second_reset` and `check_second_replacement_preserved` through the video, audio and log seams only. The game fixture and its witness remain test-only. The host gate re-exports the fixture and checks the second digest against this record, the Linux qualifier and the shipped install note.

## Sector guest

`fixtures/sector_image.h` is an original reset guest that selects modeled XBus device zero at `0x03400500`, then writes `10 00 00 01 01 00 01` to the modeled FIFO aperture `0x03400580`: READ, 24-bit LBA 1 in wire order, LBA selector 1, count one. It programs MADAM XBus DMA address/byte length at `0x03300540`/`0x03300544`, polls CLIO `0x03400040`, reads the destination into its success marker, and acknowledges bit `0x20000000` at `0x03400044`. The guest runs with F set (the reset control), so bit 29 stays pending and the guest acknowledges it instead of taking a FIQ; the authored FIQ controls clear F and unmask the bit.

The provider has three cooked 2048-byte sectors: LBA 0 ascending bytes, LBA 1 the independent repeating pattern `12 a7 3c e1 55 09 c2 6d 80 4b f6 2a 91 37 d8 5e`, LBA 2 descending bytes. The guest transfers LBA 1 to aligned DRAM `0x2000`; the test checks all bytes and guards at `0x1ffc` and `0x2800`. Markers start at `0x1800`.

Media admission accepts a nonzero whole-sector extent with at most `2^24` sectors and a caller-owned synchronous provider. The provider receives a checked LBA and private 2048-byte scratch span; it must not retain scratch or re-enter the machine. The machine copies only a full successful response, then raises CLIO completion. Reset clears transient command/DMA/deadline/IRQ state but retains the attachment. Invalid attachment preserves current media and guest tick.

The preview XBus poll word at `0x03400540` is the public-header bit model: a word write stores its low-nibble enables and is no longer counted inert, and a word read returns the stored enables plus STAT_VALID while an identify response has bytes, zero-extended; a byte read returns the same byte lane. A same-unit re-select retains the queued identify response and its read cursor, so STAT_VALID stays set; a different-unit select drops the queued response and clears STAT_VALID. The sector result stays internal to `machine_sector_status()` and is no longer exposed at this address. Byte, block and unaligned stores stay refused. The control register at `0x03400400` answers a word read with `0x00000080` and refuses byte reads and every write. The command aperture at `0x03400580` accepts word and byte stores, appending one command byte each; seven parse one command and an eighth is rejected with bus ok. The guest regression checks these values before and after the scheduled copy.

The bounded model accepts only device zero and this seven-byte one-sector READ. XBus select/FIFO/status locations are modeled apertures; status at `0x03400540` reports the poll bit model, while the CLIO bit is the guest-visible success signal. Length is bytes. Completion occurs at the 17th work boundary after the DMA length store, 16 additional committed-work boundaries; this is deterministic preview timing, not measured drive latency.

Tests distinguish incomplete, malformed, out-of-track, invalid DMA, in-flight, complete, short-provider, and provider-failure outcomes. They check missing fresh address/length, zero address only when explicitly written, untouched RAM after failed scratch writes, and success→ack→reselect→command without fresh DMA. The latter cannot call the provider, reuse the old destination, or retain a stale IRQ.

## References, limits, and handoff

Design references: [Panasonic US FZ-1 technical guide](https://3dodev.com/_media/documentation/manuals/panasonic_fz-1_-_technical_guide_us.pdf), [Opera memory map](https://3dodev.com/documentation/hardware/opera/memory_mappings), [Player Bus notes](https://3dodev.com/documentation/hardware/opera/pbus), [Portfolio custom VDL documentation](https://3dodev.com/documentation/development/opera/pf25/ppgfldr/ggsfldr/gpgfldr/creating_a_custom_vdl), [display-list patent](https://3dodev.com/_media/documentation/patents/pat5502462_-_display_list_management_mechanism_for_real-time_control_of_by-the-line_modifiable_video_display_system.pdf), [DSPP description](https://3dodev.com/documentation/hardware/opera/dsp), [Portfolio audio guide](https://3dodev.com/documentation/development/opera/pf25/ppgfldr/mgsfldr/mpgfldr/audio_hardware), [XBus notes](https://3dodev.com/documentation/hardware/opera/xbus), and [CD-ROM command table](https://3dodev.com/documentation/hardware/opera/cdrom). The `0x03300580` VDL register is also corroborated by [3DOPlay MADAM dispatch](https://github.com/trapexit/3doplay/blob/master/Madam.cpp); that source was used only as a factual comparison and no code was copied.

The exact controller apertures, CPU EI aperture, local status encoding, transfer length semantics, display list subset, line-pair layout, and work-to-device timing are approximations where references do not establish each detail. Guest callback evidence is not frontend launch or physical audio/video evidence.

Authored-vs-stock contrast: the authored exception witness takes the FIQ vector at `0x1c` from pending bit 2 (the authored identify) and pending bit 29 (the completed authored sector read). The stock build's timer words stay non-counting and no stock run was made in this phase, so the stock path does not exercise the FIQ vector. The contrast is a labelled statement, not a measurement.

The gate evidence covers a working tree based on Git HEAD `c898fa1bc33d286c0b7a6e05d2e6c20c87cc791e`, including local Phase 2 changes. Environment: Darwin arm64, Apple clang 21.0.1.1. The execution summary records the final integrated revision after review; this subtask does not create Git commits.

For Phase 3, export the same tested interactive fixture with `tools/check.sh --write-play-fixture OUTPUT` and load exactly 524288 bytes. Startup is the blue rectangle at tick `208542`. Set A after tick `300000`; packet bytes become `81 00 00 00` at `417084`, guest state changes, and the rectangle is red by `625625`; the finite stereo callback cue follows the exact values above. These are source-level milestones until a native adapter and frontend run them.
