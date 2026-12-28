# Boot witness profile and trace procedure

## Authored fixture

`fixtures/boot_image.h` is an original 512 KiB image authored for the
Threedeuce project. It contains no copied firmware or third-party code. Its
sparse initializer zero-fills the image and writes these words as explicit
big-endian bytes. This source-generated fixture has no external asset
provenance; its authorship does not grant rights to OEM firmware:

| Offset | Word | Purpose |
| --- | --- | --- |
| `0x00` | `e59ff000` | Load the reset target from the literal at `0x08`. |
| `0x08` | `03000010` | Enter the permanent ROM window. |
| `0x10` | `e3a00000` | Set `R0` to zero. |
| `0x14` | `e5800000` | Guest store selects the low DRAM mapping. |
| `0x18` | `e59f1010` | Load the independent instruction literal at `0x30`. |
| `0x1c` | `e5801100` | Store that instruction at guest RAM address `0x100`. |
| `0x20` | `e5903100` | Read the guest RAM word into `R3`. |
| `0x24` | `e3a0ff40` | Set `PC` to `0x100` using the rotated immediate. |
| `0x30` | `e3a0205a` | Executed guest RAM instruction sets `R2` to `0x5a`. |

The independent byte-table SHA-256 is
`e769d90319bbacc53f7607e8bd62334d3e96c6624295d75e348a8df280ee7156`.
This digest identifies the authored bytes; geometry admission does not
authenticate firmware content.
The canonical replay is `tools/check.sh --boot-quick`; the normal local and CI
gate is `tools/check.sh`. Both compile the authored C fixture from source.
Generated image files and compiler outputs stay in a temporary directory and
are removed when the check exits.

## Modeled reset and execution limits

The first profile follows the US NTSC Panasonic FZ-1 reset and memory
description in CPD9310013GO section 3-1-4, with the documented ARM60 semantics
for only the instructions listed below. The reset model starts at PC zero,
selects a low-ROM overlay, and clears instance-owned DRAM so replays are
deterministic. The implemented execution tracks the condition flags. It starts
in supervisor mode with IRQ and FIQ masked and can change mode. The guest
transition and instructions are based on
the [Panasonic FZ-1 technical guide](https://3dodev.com/_media/documentation/manuals/panasonic_fz-1_-_technical_guide_us.pdf),
the [ARM60 data sheet](https://3dodev.com/_media/documentation/hardware/arm60_datasheet_-_zarlink_semiconductor.pdf),
and the [Opera memory map](https://www.3dodev.com/documentation/hardware/opera/memory_mappings).

The [Panasonic FZ-1 service manual](https://www.3dodev.com/_media/documentation/manuals/panasonic_fz-1_-_service_manual.pdf#page=4)
specifies 1 MiB of ROM. The technical guide section 3-1-4 describes the
1 MiB window, the reset alias at zero, and the write-triggered remap.
The permanent range is `0x03000000–0x030fffff`. Both ROM views read the same
owned image. A 1 MiB image backs the entire window. The existing 512 KiB
authored profile backs its first half. Writes in the 1 MiB low decode
window switch the low range from ROM to RAM, decoded as described under
MSYSBits below. The store that triggers the
map change is discarded as a modeling choice because the guide does not specify
whether that write reaches the newly selected RAM. A later independent store,
read, and instruction fetch establish the RAM result. The upper ROM half is unbacked with the 512 KiB fixture. The boot
fixture touches no device address. Its trace runs on through zeroed DRAM and
VRAM, whose all-zero words are skipped conditional instructions, and stops at
the first unmapped fetch. The boot witness also uses VRAM as scratch memory.

The implemented ARM60 behavior is below. It follows the ARM60 data sheet
sections on the condition field, data processing, single data transfer and
block data transfer.

Every instruction honors its condition field. A failed condition advances
the program counter and does no register, flag or bus work. Condition `1111`
stops at decode.

Data processing covers all sixteen operations:

- The second operand is a rotated immediate, a register shifted by an
  immediate, or a register shifted by the low byte of another register. LSL,
  LSR, ASR, ROR and RRX follow the data sheet, including amounts of zero, 32
  and above.
- With the S bit set, logical operations update N and Z, take C from the
  shifter and keep V. Arithmetic operations set N, Z, C and V.
- R15 as an operand reads the instruction address plus eight. A destination of
  R15 with the S bit clear transfers control.
- Refused: a register-specified shift naming R15 in any field; a destination
  of R15 with the S bit set; `TST`, `TEQ`, `CMP` and `CMN` with the S bit
  clear or a nonzero destination field; `MOV` and `MVN` with a nonzero first
  operand field; and the halfword and long multiply encodings.

Single data swap covers the word form of `SWP`, following section 4.9 of the
data sheet:

- The word at Rn is read, Rm is written there and Rd takes the old word. Rd may
  be the same register as Rm or Rn.
- Refused: the byte form and R15 as any operand. An unaligned address stops as
  it does for other word accesses.
- A failed read or write stops with its bus diagnostic and leaves Rd unchanged.
- The data sheet locks the pair; the model has no other bus master to exclude.

Multiply covers `MUL` and `MLA`, with and without S:

- The result is the low 32 bits of Rm times Rs, plus Rn for `MLA`.
- Refused: R15 as destination or as an operand, and Rd equal to Rm, which
  gives no usable result on hardware. `MUL` ignores its unused Rn field,
  including a value of 15.
- With the S bit set, N and Z follow the result. C and V are unchanged; the
  data sheet calls C meaningless after a multiply.
- Every form takes one tick. Hardware takes a data-dependent number of cycles,
  so tick counts and video line progress are not cycle timing.

Single data transfer covers word and byte `LDR` and `STR`:

- Offsets are a 12-bit immediate or a register shifted by an immediate, added
  or subtracted. Addressing is pre-indexed with or without writeback, or
  post-indexed with writeback.
- Byte loads zero-extend, and the lowest address is the most significant
  byte. A stored R15 is the instruction address plus twelve, and a loaded R15
  transfers control.
- A failed access changes no register. Unaligned word access stops, because
  the hardware specification says the memory system aborts it.
- Refused: a register offset with bit 4 set; writeback to R15 or to the
  transfer register; an offset register of R15, or equal to a base that is
  written back; post-indexing with the W bit set; and a byte transfer of R15.

Block data transfer covers `LDM` and `STM`:

- All four addressing modes work, with and without writeback. The lowest
  register uses the lowest address, and writeback moves the base by four bytes
  for each listed register. All addresses come from the original base.
- A loaded R15 transfers control. A stored R15 is the instruction address plus
  twelve.
- Without writeback the base may be in the list: a load takes the memory value
  and a store writes the original base.
- Two S-bit forms are accepted, both loads from a privileged mode. With R15 not
  in the list and no writeback, the user-bank load writes the listed registers
  of the user bank instead of the current mode's. The base comes from the
  current mode. The data sheet warns against reading a banked register in the
  following cycle; that hazard is neither modelled nor refused.
- With R15 in the list, the load is an exception return, with or without
  writeback. It loads the current mode's registers. All words are read first,
  then the base is written back in the current mode, then the flags, control
  byte and mode are restored from the current saved status, and execution
  continues at the loaded R15. The data sheet does not settle whether
  writeback comes before the mode change, so that order is an assumption.
- Refused at decode: `STM` with the S bit; `LDM` with the S bit in user mode;
  a user-bank load with writeback; a return whose current mode has no written
  saved status, or whose saved status names an unmodelled mode; R15 as base;
  an empty list; and writeback with the base in the list. No guest can create
  a saved status with an unmodelled mode, so that one refusal is untested; the
  owner waived a direct control. An unwritten saved status is zero after reset,
  which names an unmodelled mode, so the written check on a return is not
  controlled on its own either: both checks refuse that case.
- Partial transfers fail closed, which is a modeling choice. A load commits
  registers only after every word was read. A store classifies every word
  before the first write, so a failing word leaves memory, registers and the
  mapping unchanged. A store accepts RAM and the NVRAM
  window: ROM stops as read-only, and device registers and every other address
  stop as unmapped.
- An unaligned base stops as data-unaligned. A range that wraps below address
  zero stops at its first, unmapped word.
- A store made before the remap with a low base remaps on its first word,
  discards that word and writes the rest to RAM.

Other supported forms:

- `MRS Rd, CPSR` and `MRS Rd, SPSR` read a status register into any register
  but R15.
- `MSR CPSR` and `MSR SPSR` take a register or a rotated immediate, with the
  field mask naming the flags (bits 31:28), the control byte (bits 7:0) or
  both. Other field masks are refused. The control-only field and an immediate
  that writes control bits are later ARMv3 syntax beyond what the ARM60 data
  sheet documents.
- Six modes are modelled: user (`0x10`), FIQ (`0x11`), IRQ (`0x12`),
  supervisor (`0x13`), abort (`0x17`) and undefined (`0x1b`).
- R13 and R14 are banked for each mode, with user mode as its own bank. FIQ
  also banks R8 to R12. Each of the five other modes has one saved status,
  and user mode has none. Cold reset and a load zero the banks, which is a
  modelling choice.
- A control write that selects another mode switches banks. The I and F bits
  are stored and read back. FIQ delivery for CLIO pending bits 2 and 29 is
  modelled; no IRQ is delivered.
- In user mode an `MSR CPSR` changes the flags only. The control byte is
  ignored, even when it names an unmodelled mode. A write of both fields still
  refuses reserved bits.
- A write that takes the control byte is refused when it names an unmodelled
  mode or sets bit 5. A write of both fields is refused when it sets any of
  bits 27:8. A flags-only write takes bits 31:28, and a control-only write
  takes bits 7:0 and ignores bits 31:8.
- `MRS` and `MSR` of the SPSR are refused in user mode. Reading a saved status
  that was never written is refused, and so is a flags-only or control-only
  write to one. The first write to each must take both fields.
- `MOVS pc, lr` restores the flags, control byte and mode from the current
  saved status and continues at the link address of the mode being left. It is
  refused when the current mode has no written saved status. Other forms with
  the S bit set and R15 as destination stay refused.
- These edge rules are unmeasured choices: a control-only write ignoring bits
  31:8, user mode ignoring an invalid control field, and the refusal of a
  partial first SPSR write.
- `SWI` is taken when its condition passes, and its comment field is ignored.
  The address of the following instruction goes to the supervisor R14 and the
  whole status to the supervisor saved status. The mode becomes supervisor and
  IRQ is disabled; the F bit and the flags are unchanged. Execution continues
  at vector `0x00000008`. It takes one tick and makes no data access. From
  supervisor mode it overwrites that mode's R14 and saved status.
- `MOVS pc, lr` can enter user mode, and `SWI` with an `LDM` return makes the
  round trip from user mode to supervisor mode and back.
- Every PC write is word-aligned by dropping bits 1:0. This is inferred from
  data sheet section 3.3 and the memory interface description, which do not
  state it. It settles the v0.2 review item on unaligned branch targets.
- `B` and `BL` use the signed 24-bit displacement relative to PC plus eight
  and modulo-32-bit target arithmetic. A taken `BL` saves the following
  instruction address in R14. A skipped `BL` leaves R14 intact.

CLIO AUDOUT at `0x03400024` stores the documented enable, word-select,
clock-edge, and timing fields for word readback. Cold reset initializes
the modeled control to zero with output disabled. Writes with bits outside
those fields stop at the bus boundary and preserve the control word. This
slice models register state. The authored PCM path still uses its existing
fixed sample clock. See the [CLIO audio control specification](https://3dodev.com/_media/documentation/hardware/opera/opera_-_hardware_addresses_1993-10-20_.pdf#page=22).

CLIO ADBCTL at `0x03400088` accepts the documented Philips and Brooktree
interface selectors, zero and one. Word readback returns the selected
value, and cold reset restores zero. The selector records configuration
without changing the authored scanout timing. See the [CLIO ADBCTL
specification](https://3dodev.com/_media/documentation/hardware/opera/opera_-_hardware_addresses_1993-10-20_.pdf#page=26).

CLIO ADBIO at `0x03400084` models pins 0 and 1 (bits 0 and 1) and their
direction bits (bits 4 and 5). A word write is accepted when no other bit is
set. A word read returns the direction bits, and each pin bit only where its
direction bit makes it an output; an input pin reads pulled low. A write with
any other bit stops at data-write and keeps the latch. Cold reset clears it.

The modeled cold reset sets CLIO CSTATBITS bit 0 at `0x03400028`. Word
reads return the power-on latch. Writing zero clears it. Writing one can
preserve it, and a cold reset can reassert it. Other command bits remain
unsupported. See the [Opera hardware address specification](https://3dodev.com/_media/documentation/hardware/opera/opera_-_hardware_addresses_1993-10-20_.pdf#page=23).

Word writes to offsets `0x00`, `0x04`, `0x08` and `0x18` from `0x03100000`,
in the SlowBus range wired to the Brooktree video encoder, complete and are
reported to the bus observer. The register functions and reset values are
undocumented in the sources reviewed, so these writes have no modeled video
effect, and reads and other offsets stop at the bus boundary. See the [SlowBus
map](https://3dodev.com/_media/documentation/hardware/opera/opera_-_hardware_addresses_1993-10-20_.pdf#page=21).

Supervisor word writes to MADAMREV at `0x03300000` are diagnostic strobes.
The model does not check the processor mode on bus accesses. The bus observer reports the write and the device state is preserved. A word
read returns `0x01020000`, the documented Green revision. No FZ-1 board was
measured, so that value is an assumption about this unit.

MADAM MSYSBits at `0x03300004` is a read/write word that resets to `0x29`,
the fitted 1 MiB + 1 MiB DRAM and 1 MiB VRAM map. The specification gives
zero at reset; the fitted value is a modeling choice. A write is accepted
when all bits above 6 are clear, the VRAM field in bits 2:0 is 1 or 2, the
first DRAM set field in bits 6:5 is 0, 1 or 2, and the second set field in
bits 4:3 is 0 to 3.

The stored value decides the map from address zero:

| Part | Field | Window size |
| --- | --- | --- |
| First DRAM set | bits 6:5 | 0, 1 or 4 MiB |
| Second DRAM set | bits 4:3 | 0, 1, 4 or 16 MiB |
| VRAM | bits 2:0 | 1 or 2 MiB |

An empty set takes no address space. The DRAM window is clipped to 16 MiB less
the VRAM size, and VRAM follows it. Each fitted DRAM set repeats every 1 MiB
inside its window. Only the first VRAM MiB is fitted: a second MiB reads zero
and discards writes. Addresses past the total are unmapped. Before the remap,
the low 1 MiB belongs to the ROM overlay and DRAM is hidden from the CPU,
while VRAM above that MiB is visible.

The same decode serves CPU access, inspection, the player bus, sector DMA and
scanout. Device transfers ignore the CPU overlay. The player bus and sector
DMA need one contiguous run of DRAM, and the display list and bitmap need one
of VRAM. The first and last bytes are checked when the transfer is programmed
and again when it happens.

These are unmeasured modeling choices: the fitted sets repeating inside larger
windows, the unfitted VRAM MiB reading zero, the 16 MiB clip, the order of the
sets, and the refresh reads below returning zero.

Word reads of `0x03206100` and `0x03206900`, two VRAM refresh addresses,
return zero and have no effect. Other widths, writes and neighbouring
addresses are refused.

SLTime at `0x0330000c` is a read/write word that resets to `0x007fffff` and
accepts bits 22:0. A refused value stops at data-write and preserves the stored
word. Byte access to these words is refused. See the [MADAM register
specification](https://3dodev.com/_media/documentation/hardware/opera/opera_-_hardware_addresses_1993-10-20_.pdf#page=8).

## Devices used between the DRAM entry and the unpacked image

The public [Portfolio OS sources](https://github.com/trapexit/portfolio_os)
corroborate the addresses and uses below: `clio.h`, `madam.h`, `inthard.h`,
`ramdevice.c` and `sportdev.c`. They belong to a later system than the FZ-1
boot code, so they are not proof of its behavior. No code was copied from them
or from an emulator. Each refusal stops with the existing typed bus status and
changes no register, memory or device state.

### Video line counter

A word read of `0x03400034` returns the video line in bits 10:0 and the field
parity in bit 11. There are 263 lines per field, and the field period is the
same 12,512,500,000 / 60,000 attempted instructions that paces the field
latch.

The counter is derived from attempted guest work only. **It is not hardware
timing**: a guest that waits for a line waits for an instruction count, and no
cycle, pixel or scanline duration is modeled. Line 0 of field 0 at reset is an
unmeasured choice. Word writes, byte access and block stores are refused.

### MADAM control

MCTL at `0x03300008` is a read/write word that resets to zero and accepts
values with no bits outside bits 13 and 14, the display enables, and bit 16,
the fence enable (`0x16000`). The bits are stored for readback and have **no
DMA, scanout or fence effect**. The reset value of zero is an unmeasured
choice. Other values and byte access are refused.

### Horizontal delay

HDelay at `0x03400080` accepts a word store of at most `0xff`. It has no
effect and holds no state. Larger values, loads and byte access are refused.

### NVRAM

The window `0x03140000` to `0x0315fffc` holds 32768 bytes, one in the low byte
of each word. A word store keeps the low byte of any value and a word load
returns it zero-extended. `LDR`, `STR`, `LDM` and `STM` work before and after
the remap. A block store classifies every target first, so a range that leaves
the window writes nothing. Byte access and the neighbouring addresses are
refused, and an unaligned address stops as data-unaligned.

NVRAM here is **volatile**. It belongs to one machine instance, a load or
reset clears it, and there is no persistence or save-memory export.

### SPORT page operations

Page N is the 2048 bytes of fitted VRAM at offset N times 2048, for 512 pages,
whatever MSYSBits selects.

| Access | Address | Effect |
| --- | --- | --- |
| Word `LDR` | `0x03200000 + 4N` | Copy page N into the latch and return zero. |
| Word `STR` of `0xffffffff` | `0x03200000 + 4N` | Copy the latch to page N. |
| Word `STR` of any value | `0x03202000` | Store the 32-bit fill color. |
| Word `STR` of `0xffffffff` | `0x03204000 + 4N` | Fill page N with the color. |

A copy is refused until a page was latched since reset, and a flash until a
color was stored. Refused as well: any other store mask, addresses past the
last page, other addresses in these ranges, byte access, `LDM`, `STM` and
instruction fetch. Inspection of the latch range reports it unmapped and does
not load the latch.

The latch and copy follow the Portfolio driver's use of the ranges. The color
register holding a full 32-bit value and the flash filling a page with it rest
on emulator behavior only. These are unmeasured choices: the latch holding the
data from load time, and the refusal of partial SPORT masks. The video line
window in which a guest may wait before these accesses is not enforced.

Word reads of NVRAM, the line counter and MCTL are not distinguished from
instruction fetches or block loads, as for the other register reads.

The model has these open limits:

- The MSYSBits map is checked by authored guests. Supplied-firmware traces
  report the configuration value held at the first stop after a DRAM entry.
  No board was measured. SLTime has no timing effect.
- Reads of the high part of the low overlay are refused. In the SVF range only
  the SPORT accesses above and the two refresh reads are accepted.
- Supplied-firmware traces continue past operator task creation and the
  operator task's first software interrupt to a user-mode fetch of the address
  where the RAM device creation returns, and stop on a word write to a device address the machine does not
  map. That shows the addresses were reached, not that the kernel handler, the
  operator task or the RAM driver works or that any device matches a board.
- The store that triggers the remap is discarded.
- Byte swap, `STM` with the S bit (the user-bank store) and the refused S-bit forms
  of `LDM` stop at decode. Software interrupt and a recoverable data abort are
  modelled: a poll read of a selected absent expansion unit enters ABT at vector
  `0x10` and returns through `SUBS pc, lr, #8`; FIQ delivery for CLIO pending
  bits 2 and 29 enters FIQ at `0x1c` when unmasked in mask bank 0 and CPSR F is
  clear. Every
  other failed access stops the machine and no IRQ is delivered.
  The exception entry and return evidence is recorded in
  [the exception witness](exception-witness.md).

Other instruction encodings, unaligned
data accesses, unsupported or unbacked addresses, and unsupported device
behavior stop at the first attempted instruction. Every attempted instruction counts
one provisional guest tick, including a failed attempt. This work quantum is
independent of the nominal 12.5 MHz clock and makes no cycle-timing claim.
Budget exhaustion is resumable; guest faults retain their first stop until a
successful load or reset. Event callbacks are synchronous and instance-local;
they must not re-enter the same machine.

## Devices used during kernel initialisation

These are word registers, except where a row states another width. Each refusal
stops with the existing typed bus status and changes no register, memory or
device state. Byte access and block stores are refused for every row whose
accepted-write column does not state otherwise. Cold reset and a load zero the
stored ones. A block load and an instruction fetch read these words as a word
load does, so a branch to `0x0340c000` runs two zero words and stops at
`0x0340c008`.

| Address | Register | Accepted write | Read | Reset |
| --- | --- | --- | --- | --- |
| `0x03300008` | MADAM control | bits 13, 14 and 16 | stored | 0 |
| `0x03300020` | MADAM abort bits | 0 clears the latch; any nonzero is refused | the latched bits | 0 |
| `0x03300218` / `0x0330021c` | MADAM fence 0, left / right | any | stored | 0 |
| `0x03300238` / `0x0330023c` | MADAM fence 1, left / right | any | stored | 0 |
| `0x03400000` | CLIO revision | none | `0x02020000` | fixed |
| `0x03400004` | CSysBits | bits 23:0 | stored | 0 |
| `0x0340000c` | Vertical interrupt line 1 | bits 10:0 | stored | 0 |
| `0x03400048` / `0x0340004c` | Interrupt mask bank 0, set / clear | any | the mask, at both addresses | 0 |
| `0x03400068` / `0x0340006c` | Interrupt mask bank 1, set / clear | any | the mask, at both addresses | 0 |
| `0x03400100` to `0x0340017c` | Sixteen timer count and reload pairs | bits 15:0 | stored | 0 |
| `0x03400200` / `0x03400204` | Timer control 0 to 7, set / clear | any | the control bits, at both addresses | 0 |
| `0x03400208` / `0x0340020c` | Timer control 8 to 15, set / clear | any | the control bits, at both addresses | 0 |
| `0x03400220` | Timer slack | bits 9:0 | stored | 0 |
| `0x03400408` | CLIO expansion bus type (timing fields) | any word | no effect | none |
| `0x03400400` | XBus control | none | `0x00000080` on a word read; byte reads refused | fixed |
| `0x03400540` | XBus poll | a word stores its low-nibble enables and is no longer counted inert | the public-header bit model: the stored enables plus STAT_VALID while the response has bytes, a word read zero-extends the byte | 0 |
| `0x03400580` to `0x034005bf` | XBus command aperture | word and byte stores append one command byte; seven parse and an eighth is rejected with bus ok | none | none |
| `0x0340c000` | FMV card ID word | none | 0 | fixed |
| `0x0340c004` | FMV card Uncle word | 0 | 0 | 0 |

A write to a set address turns on the bits that are one in the value. A write
to a clear address turns them off. The CLIO pending word at `0x03400040` and
its clear at `0x03400044` behave as before.

**No IRQ is delivered, timers do not count and nothing is protected.** FIQ
delivery for CLIO pending bits 2 and 29 is modelled: a set bit in mask bank 0
unmasks its source and a clear CPSR F lets it deliver. Mask bank 1, the timer
words, the fence enable and the fence words are only stored. Real hardware would
probably take vertical interrupts during this part of the boot.

The machine counts the word writes it accepts and drops: those to
`0x03400408` and the four encoder offsets above. A poll-word store now stores
its low-nibble enables and is no longer counted. The count does not
identify the register: one encoder store followed by a refused neighbour of
`0x03400408` counts one, as one timing word store does. It counts reads and
refused writes never. The horizontal delay and the MADAM revision strobe stay
outside the count. The tracer reports the count in an `inert-accesses` line
only when it is above zero. The machine also keeps a latch of every CLIO
pending bit it has raised since reset, which the guest cannot clear. A set
latch bit means the bit was raised, not that anything was delivered.

These are assumptions that no board measurement supports:

- Every stored word above resets to zero.
- A word write of any value to `0x03400408` has no effect. No board was
  measured and whether real hardware needs the timing fields is not known. A
  byte read, a byte store, a block store, an unaligned store and the
  neighbouring words at `0x03400404` and `0x0340040c` still stop at the bus
  boundary; a word read of `0x03400400` answers as its row states.
- A word read of `0x03400400` returns `0x00000080`, the `XB_CPUHASXBUS` bit of
  the public 1994 Portfolio OS header. This is a public-header fact, not a
  measured hardware value; no board was measured.
- The command aperture accepts word stores. The public 1994 Portfolio OS
  header declares the aperture `vuint32[16]`, but the ROM's width is unmeasured,
  so both widths are accepted. The upper 24 bits of a word store are ignored.
  These are public-header facts, not measured hardware.
- The CLIO revision is `0x02020000` on an FZ-1.
- `0x0340c000` reads zero: no expansion card fitted; no board measured; whether
  real hardware aborts or returns another value is not known.
- `0x0340c004` reads zero. Whether real hardware aborts there is not known.
- `0x03300020` latches bit 2 when a poll read of a selected absent unit enters
  the data abort. A zero write clears the latch and a nonzero write is refused.
  The bit value and the zero-write clear convention are assumptions; whether
  real hardware aborts or clears another way is not known.
- The field widths of CSysBits, the vertical interrupt line, the timer words
  and the slack word. An over-wide value is refused where an emulator
  truncates it.
- A mask read returns only the stored bits, without the hardwired bit 31 that
  an emulator adds to bank 0.
- The fence enable bit can be stored with no fence effect.
- The four fence words hold a full 32-bit word, reset to zero and protect no
  memory. Their field widths and reset values are not established.

Register facts (addresses, widths and set and clear behavior) were read from
[opera-libretro](https://github.com/libretro/opera-libretro)
(`libopera/opera_clio.c`, FreeDO licence), and names from the
[Portfolio OS headers](https://github.com/trapexit/portfolio_os) `clio.h`,
`madam.h` and `inthard.h`. No code was copied. Whether this note is enough for
any later distribution is an open owner question.

## Conditional supplied-firmware comparison

The comparison selector is the Opera BIOS inventory entry Panasonic FZ-1 US,
`panafz1.bin`, 1 MiB, MD5
`f47264dd47fe30f73ab3c010015c155b`. That published identifier is only a
candidate selector. It establishes neither rights to any image nor a match to
an individual board. Source checks use generated inputs only. Any stock
trace is a separately authorized local observation.

When a lawful local image and separate execution authorization are available,
use this bounded procedure:

1. Record the source revision, host and compiler versions, and the scope of
   authorization. Establish the image's lawful provenance separately from
   matching its candidate identifier.
2. Confirm the extent is exactly 1048576 bytes and compute its MD5 and SHA-256
   locally. Compare the extent and MD5 with the candidate selector above.
   Keep the image and its path in ignored local or external storage. From the
   repository root, set `IMAGE` and `DIGEST_OUTPUT` to private local paths
   outside version control, then run:

   ```sh
   umask 077
   wc -c < "$IMAGE"
   openssl dgst -md5 < "$IMAGE" > "$DIGEST_OUTPUT"
   openssl dgst -sha256 < "$IMAGE" >> "$DIGEST_OUTPUT"
   ```

   Continue only if the extent and candidate MD5 match and lawful provenance
   and separate execution authorization are established. The digest commands
   read from stdin and do not expose the local image path in their output.
3. Build the trace entry point used by the smoke test. From the repository
   root, set `TRACE_EXE` to a private local output path and run:

   ```sh
   clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion \
     -Wshadow -Wstrict-prototypes -Werror -O2 src/machine.c \
     tools/trace-firmware.c -o "$TRACE_EXE"
   ```
4. With the previous checks complete, set `TRACE_OUTPUT` and `TRACE_TIMING`
   to private local paths. Run the trace once:

   ```sh
   trace_status=0
   /usr/bin/time -p perl -e 'alarm 15; exec @ARGV' \
     "$TRACE_EXE" "$IMAGE" > "$TRACE_OUTPUT" 2> "$TRACE_TIMING" \
     || trace_status=$?
   ```

   The runner reads at most 1048577 bytes to detect oversized files,
   starts from cold reset, and allows
   10000000 attempted guest instructions. The basis for that cap is that the
   boot stub's fixed delay loop alone is about 2.0 million instructions and the
   estimated total to the unpacked image's entry is about 2.8 to 3.7 million,
   while a line poll that never ends is still stopped within 50 guest fields.
   These are estimates from static reading, not measurements. The 15-second Perl alarm bounds an
   unexpected host-side hang separately from the guest work budget. `/usr/bin/time`
   reports host elapsed time independently. On the documented macOS host, the
   alarm probe returned status 142; this status is an observed platform
   convention, not a POSIX guarantee. Inspect `TRACE_OUTPUT` and
   `TRACE_TIMING` together to classify the result: `admission invalid` is an
   admission refusal, `host-open-failed` or `host-read-failed` is a host input
   failure, and a `first-stop` tuple after successful admission is the guest
   outcome. Treat alarm evidence as a host timeout; other abnormal process
   failures are host execution failures. A guest fault or exhausted guest
   budget is distinct from either host result. Milestone output is unbuffered
   and LF on every host, so it remains if the host alarm fires. The trace includes only fetch,
   remap, successful post-remap fetch, DRAM entry, kernel image, entry and C
   entry, operator creation, operator entry and operator code in user mode,
   software interrupt vector and return, the RAM
   device return, the
   processor mode on the checkpoint lines, faulting data address with its
   direction and width,
   the first expansion bus access (`expansion-access`), the first expansion
   control read (`expansion-control`), the first command write after a select
   (`expansion-command`), the first poll read after a command
   (`expansion-status`), the authored identify (`xbus-identify`), the first
   status-valid poll read (`xbus-status-valid`), the first status response read
   (`xbus-status-read`), the first data-abort entry (`data-abort-entry`) and
   the first data-abort return (`data-abort-return`), the inert access count,
   the raised interrupt sources,
   the memory configuration value after a DRAM entry, guest-work and first-stop
   fields; the expansion-bus and exception lines carry no firmware-derived
   command or status bytes and no saved link; it
   omits the local path and other registers. Lines that start with `private-`
   carry what comes from the image or describes it: a refused write value,
   branch edges, returns from supervisor to user mode and one refused
   instruction word. They stay in the private
   output and are never recorded.
   Keep the trace, timing, and digest output files private.

   `tools/trace-stock.sh` does steps 3 and 4 in one command. Copy
   `.env.example` to the ignored `.env` and set `THREEDEUCE_FZ1_IMAGE` there;
   a relative path is taken from the repository root, and a variable already
   set in the shell takes priority. The script builds the tracer and runs it
   once under the same alarm, without printing the image path. It times the run
   only where `/usr/bin/time` exists.

   Each run keeps an owner-only `.local/stock-runs/phase-P/N/` directory with
   the tracer binary, `trace.out`, `trace.timing` and `record`. The record
   holds the source revision, the image SHA-256 and the exit status. The
   tracked `tools/stock-allowance` names the phase `P` and the number of runs
   granted for it, so a new or larger grant is a commit. Every attempt that
   reaches the guest start counts, including a host timeout or a crash; its
   record may lack the status if the script itself was stopped. A refusal or a
   compile failure does not count. Besides an unset or unreadable image, the
   script refuses a missing or malformed allowance, a run past the allowance,
   and a tracked change or untracked file under `src/` or `tools/`.

   The count is per checkout. Deleting `.local` or running the tracer by hand
   bypasses it, and there is no tamper protection: it guards against mistakes,
   not evasion. The runner is not exercised on Windows. It does not check
   extent, compare the digest with a known value or check authorization, so
   steps 1 and 2 still come first. To load the same setting for step 2, run its
   commands through the loader, for example
   `tools/with-env.sh sh -c 'wc -c < "$THREEDEUCE_FZ1_IMAGE"'`, from the
   repository root.
5. Preserve only the candidate identity, source and environment, local digest,
   authorized scope, sanitized milestone/stop tuples, the separate host
   elapsed result, and disposition in ignored local or external storage.
   Record host timeout, host execution failure, and guest stop independently.
   Record the firmware outcome as unavailable, mismatched, unsupported before
   milestone, budget-stopped, or reached. Do not retry automatically; resolve
   the first result before any separately authorized follow-up run.

The authored transcripts live in `tests/transcripts`. The source trace smoke
repeats the authored positive trace, checks a remap
followed by an unbacked fetch, and checks a loop at the guest-work limit. It
exercises a generated 1 MiB image through the upper reset alias and last
permanent ROM word. Short, oversized, absent and unreadable inputs exercise
the refusal and host failure paths. The remap line reports the transition itself. A separate
`post-remap-fetch` line is emitted only for the first later fetch whose bus
status is successful while the low DRAM map is selected; permanent-ROM fetches
remain possible under that map.

A `dram-entry` line reports the first successful fetch of address zero whose
word came from DRAM. A fetch from the ROM overlay, or from VRAM when both DRAM
sets are empty, prints no line. It reports a fetch: by itself it does not prove
that the guest copied anything there or sized memory correctly. The authored
sizing guest therefore also asserts its final MSYSBits value. A `data-fault`
line gives the address of the last refused data access, its direction
(`read` or `write`) and its width (`word`, `byte` or `block`), just before a
`first-stop` in a data stage. Neither line carries instruction or data words.

An `expansion-access` line reports the first read or write of any width and
any bus status in the select window (`0x03400500` to `0x0340053f`), the poll
window (`0x03400540` to `0x0340057f`) or the command window (`0x03400580` to
`0x034005bf`), with its tick, `kind` (`select`, `poll` or `command`), `access`
and `bus` status. It prints once, ahead of any `data-fault` line, and a refused
access counts. A `width` field appears only when the machine reports one, which
it does for a refused access. The words just below and just above the three
windows print nothing. The select and poll answers come from the authored
sector model, so the line records that the firmware touched a window and what
the bus answered, not what real hardware would have answered.

An `expansion-control` line reports the first read of the expansion bus control
register at `0x03400400`, whatever the bus answered, with its tick, address and
`bus` status, and a `value` field only when the bus answered. A refused byte
read still prints it, without a value. The value is the fixed bit-7 answer
above, so the line shows that the firmware read the register and what the bus
said; it does not show that the firmware checked the bit or took the intended
branch.

An `expansion-command` line reports the first command-window write after any
access in the select window, with its tick, address and `bus` status. It
carries no value and no width: an accepted write has neither, and the line
records the sequence, not the command bytes. It does not show what the command
was, that it was well formed, or that the device acted on it.

An `expansion-status` line reports the first poll-window read after the command
write, with its tick, address and `bus` status, and a `value` field only when
the bus answered. The value is the modeled poll byte: the stored low-nibble
enables plus STAT_VALID while the identify response has bytes. It is not the
sector result, which stays internal to `machine_sector_status()`. The line
records what the model returned, not what a drive would have returned. The
authored sector guest polls the CLIO pending word at `0x03400040`, not the XBus
poll word, so its media and no-media transcripts carry `expansion-command` but
not `expansion-status`; the authored word-path guest is the positive for both.

An `inert-accesses` line is printed only when the count described above is
above zero.

An `interrupt-raised` line shows every pending bit the machine has raised
since reset, as eight hex digits, and prints only when one is nonzero. Raised
is not delivered: the line reports the sticky raised latch, not that the guest
took an interrupt. A raised bit is separate from pending (the `0x03400040`
level, cleared by a `0x03400044` write) and from delivered (an actual interrupt
entry). Identify raises bit 2; Phase 27 delivers bits 2 and 29 as FIQ when
unmasked in mask bank 0 and F is clear. The data
abort is an exception entry, not an interrupt delivery. Only the gate can
reach a nonzero value with an authored guest, because the authored sector
provider exists under `TRACE_AUTHORED_MEDIA`, which only `tools/check.sh`
defines. `tools/trace-stock.sh` never defines it, and the gate runs the stock
runner's own binary on the authored sector guest to show that it prints no such
line.

Four lines are private. After a `data-fault` line for a write,
`private-value` gives the refused word or byte; for a block store it is the
first refused word. After `kernel-c-entry`, `private-branch` gives the tick,
source and target of the first non-sequential DRAM fetch made from each source
address, where both are from `0x00010000` to below `0x00020000`. It follows any
other line for the same fetch, and there are at most 16384 of them. The source
is the fetch just before, so the line shows control flow without any
instruction word. A fetch from outside DRAM makes no line, and neither does the
next DRAM fetch after it. `private-instruction` comes just before a
`first-stop` in the decode stage when the last fetch was in user mode, or in any
mode after `operator-create`. It carries that one instruction word, which is
never recorded. After `swi-return`, `private-return` gives the tick and address
of each user-mode DRAM fetch whose previous fetch was in supervisor mode, at
most 256 of them. It follows any `ram-device-return` line for the same fetch.

A `kernel-image` line reports the first successful DRAM fetch of
`0x00010000`, where the unpacked image starts. A `kernel-entry` line needs the
four header words fetched from DRAM in order: `0x00010000`, `0x00010004`,
`0x00010008` and `0x0001000c`. Other fetches may come between them, so the
header may call routines that return to it. Each fetch of `0x00010000` begins
the order again, so words fetched in an earlier pass do not count. The fetch of
`0x0001000c` that completes the order arms one check: if the very next fetch is
a successful DRAM fetch, a `kernel-entry` line reports its tick and address.
The address is the one observed, never a fixed value, and each line prints at
most once. `kernel-image` may therefore belong to an earlier pass than
`kernel-entry`. A path that leaves out a header word, or fetches outside DRAM
right after the last one, gets no `kernel-entry` line. These lines report
fetches. They do not prove that anything was unpacked, that the header or the
target holds a kernel, or that any of it runs correctly: a guest that runs on
through zeroed DRAM passes the same addresses and reports the entry
`0x00010010`.

A `kernel-c-entry` line reports the first successful DRAM fetch of
`0x00011928` after a `kernel-entry` line. It prints at most once. It is an
address report only: it does not show that the code there is the kernel's C
code or that anything before it ran correctly.

An `operator-create` line reports the first successful DRAM fetch of
`0x00011858` after `kernel-c-entry`. It prints at most once. The address comes
from static reading of where the kernel creates the operator task. The line is
an address report: it does not show that a task was built.

The `kernel-image`, `kernel-entry`, `kernel-c-entry`, `operator-create`,
`operator-entry`, `operator-code`, `swi-vector`, `swi-return` and
`ram-device-return` lines end with
`mode=`, the processor mode
of the fetch in hexadecimal (`13` is supervisor, `10` is user). An
`operator-entry` line reports the first successful user-mode DRAM fetch of
`0x00020000` after `kernel-c-entry`. An `operator-code` line reports the first
successful user-mode DRAM fetch of `0x00020100` after `operator-entry`. A fetch
of either address in another mode prints nothing and does not use up the line.
Both addresses come from static reading. The `operator-entry` and
`operator-code` lines report fetches at those addresses in user mode and print
even over zeroed memory, so they do not show what code is there. Nor do they
show that the operator task works.

A `swi-vector` line reports the first successful supervisor-mode DRAM fetch of
`0x00000008` after `operator-code`. It relies on software interrupt being the
only exception that enters at this vector: a data abort enters ABT at `0x10`
and a FIQ enters FIQ at `0x1c`, so neither prints this line. After
a user-mode fetch, nothing else leads to supervisor mode at `0x08`. A
`swi-return` line reports the first successful user-mode DRAM
fetch of `0x00020a30` after `swi-vector`. That address comes from static
reading. Each line prints at most once, and a fetch that misses a condition
does not use up the line. They report fetches only: they do not show that the
kernel handler works or did the right thing.

A `ram-device-return` line reports the first fetch of `0x000210f0` that meets
all four controlled conditions: a successful DRAM fetch, in user mode, after
`swi-return`, whose previous fetch was in supervisor mode, and whose previous
user-mode fetch was at `0x000210ec`, the word before it. The address comes from
static reading of where the RAM device's `CreateItem` software interrupt
returns. The line shows a user-mode fetch of that address straight after
supervisor mode, preceded by a user-mode fetch at the word before it. It does
not show which call that was or that its handler did its work. An `MSR` to
user mode that falls through, and a software interrupt elsewhere whose handler
returns to the address, do not print it. Nor does it show a valid item or a
working driver. The line has four controlled conditions and no software-interrupt-word check.

The first-stop tick is the zero-based attempted instruction where a guest
fault occurs. `guest-work attempted` is the total attempt count, including a
faulting attempt. For budget exhaustion, the stop tick and attempted count are
both 10000000 because all 10000000 instructions completed. Neither value is host
elapsed time or a nominal clock count. Authored trace evidence does not stand
in for a supplied-firmware result.

### Supplied-firmware stop record (Phase 26)

The model changed: a same-unit re-select now retains the queued identify response
and its read cursor in both select paths, so the documented identify poll can see
status-valid. A different-unit select still drops the response. This is model
wording, not a measured value.

Two cold runs at one committed revision, with the model frozen before the first
run, agreed byte-for-byte on their private traces. Both exited zero and both
name the same revision. The canonical gate printed `canonical gate: pass` at
that revision before the first run.

The next stop past the status read is a guest stop: both runs stopped at the
same data write to an unmapped address in the data-write stage. The stop is not
the 10,000,000 guest-work cap and not a model defect; the cap is unchanged. The
stop address is not one of the public expansion windows, so it is not named
here. The first-stop tick, the guest-work count and the exact stop address stay
in the ignored owner-only run directory, and the image is never named or hashed
here.

This is a stop-class observation, not model validation. It rests on the labelled
assumptions recorded for the phase: the public-header poll and status bit model,
the absent-unit trigger, the fitted unit map, the authored identify response, the
read-cursor shape, the same-unit retention and the two-level enable path, with
the bit and command layout facts from the public 1994 Portfolio OS header. The
claim does not include identify proper, status bytes, a drive, a disc read or a
region, and it is not a player-visible change.

### FIQ delivery record (Phase 27)

There is no player-visible change. The claim is authored-only FIQ delivery for
CLIO pending bit 2 (expansion bus) and bit 29 (expansion DMA) when the source is
pending, unmasked in mask bank 0 and CPSR F is clear. Entry is at vector `0x1c`
in FIQ mode, with `SPSR_fiq` set to the old CPSR, `LR_fiq` set to the next
instruction plus four, and F and I set; the handler returns through
`SUBS pc, lr, #4`. Entry does not acknowledge the source, so delivery is
level-triggered and an uncleared source re-enters at the next boundary. A
synchronous data abort is taken during the faulting instruction and wins a
contested boundary while the FIQ stays pending.

The labels are that identify proper, real status bytes, a drive, a disc read and
a region stay unclaimed; the mask bank 0 polarity and the two-source set are
authored assumptions; and the stock path did not exercise the FIQ vector. The
authored controls are the entry state, bit 29, the mask and F negatives, the
no-acknowledge pair, abort-over-FIQ priority, the tracer entry and return, and
the jump negative. Each guard-removal probe failed its named assertion and was
restored.

The Phase 26 measured stop is unchanged: both cold runs stopped at a guest data
write to an unmapped address in the data-write stage, not at the guest-work cap.
The distance stays private.

The next step is Phase 28, the second playable on macOS and the Deck. The stock
path resumes only if the owner chooses, and the disc-media decision remains
open.

This phase made no stock run, no allowance and no package member change.

## Native source contract inspected

The adjacent `../libfuturo` checkout was inspected read-only at revision
`267122b8bd8dad82707c10444bbf25eaa33f65a5`. Its public header blob is
`4f98144f43bf944c69897d741bb7e2f410276782`. Reproduce the evidence from that
checkout with:

```sh
git show 267122b8bd8dad82707c10444bbf25eaa33f65a5:include/libfuturo/libfuturo.h
git rev-parse 267122b8bd8dad82707c10444bbf25eaa33f65a5:include/libfuturo/libfuturo.h
```

`lf_load_request` contains one borrowed `content_data` span, its byte extent,
and a configuration ID. The `lf_load` contract borrows the input byte span for
that call; a successful implementation owns any retained copy. There is no
second field for firmware. `lf_copy_media` copies the loaded profile's
persistent-media span to caller-owned memory. `lf_import_media` borrows a
caller-owned media span for the call and imports it into the matching loaded
media slot before positive guest advancement. Neither function is a bounded
random-access sector provider.

Phase 2 should evaluate `lf_set_input` sampling, `lf_run_request` video and
audio capacities, and `lf_profile` work limits (`max_work_units`,
`max_guest_units`, `atomic_quantum_units`, and `max_overshoot_units`),
`time_unit`, and `input_sampling`. The independent machine API already has a
typed firmware admission result and owns its accepted image copy. It needs
no libfuturo build or link; installed-consumer and adapter decisions remain
for their assigned phase.
