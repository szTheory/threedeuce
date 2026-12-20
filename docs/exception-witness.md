# Phase 24 exception witnesses

The source-only exception witnesses run authored reset guests through the shared machine core. They establish exception entry and return state, the absent-unit data abort, the expansion-bus presence model and the poll/status model. They do not establish a frontend launch, physical playback, hardware timing, or OEM compatibility.

## Replay and export

```sh
tools/check.sh --exception-quick
tools/check.sh --boot-trace-check
tools/check.sh --platform
tools/check.sh
```

`tools/check.sh --exception-quick` builds and runs `tests/exception_witness.c`. The canonical gate also runs the witness under AddressSanitizer and UndefinedBehaviorSanitizer, passes it through the static analyzer, and compares the three pinned transcripts (`xbus-identify`, `data-abort`, `data-abort-jump`) twice each. The witness binary also exports its guests by name with `--write-<name> PATH`; the exports are disposable.

## Authored guest

`tests/exception_witness.c` carries a local big-endian guest builder. It writes a sparse image, loads a machine, advances it with an explicit budget and asserts the returned status, the stop tick and address, the register and device state, and the event log. Every fixture ends in an undefined instruction, a spin, or a budget stop, so the evidence is deterministic and bounded.

The abort guest clears `I` and `F`, selects an absent expansion unit and reads the poll word. The faulting load enters the data-abort exception; a handler that selects a present unit returns with `SUBS pc, lr, #8` and the retried poll succeeds. The identify guest selects unit zero, sends the seven-byte `0x83` command, reads the poll word and then the queued response. The return guests enter ABT mode, optionally write a saved status, set the link register and return with `SUBS pc, lr, #imm`.

## The model

One shared entry helper reads the old status before the bank switch and writes the link register and saved status after it. Software interrupt enters SVC at vector `0x08`; an absent-unit poll abort enters ABT at vector `0x10`; FIQ delivery is Phase 27 and will enter FIQ at vector `0x1c`.

| Exception | Return instruction | Notes |
| --- | --- | --- |
| Software interrupt | `MOVS pc, lr` | Existing fetch-keyed `swi-vector` and `swi-return` lines stay. |
| Data abort | `SUBS pc, lr, #8` | The retry target is the faulting instruction. |
| FIQ (Phase 27) | `SUBS pc, lr, #4` | The decoder is shared; delivery is not in this phase. |

The return decoder accepts only the immediate `SUB` form with `Rn = 14`, `Rd = 15` and `S = 1`, and only with a written saved status for the current mode. A shifted `MOVS pc, lr`, an `S = 0` form, `SBCS` and register-operand forms stay refused.

A data-abort entry starts in ABT mode (`0x17`). `SPSR_abt` holds the pre-abort CPSR with `I` set and `F` unchanged; `LR_abt` is the faulting instruction plus eight. The abort commits no destination register, writeback or store. The no-commit controls pre-load the destination (and, for the writeback form, the base) with a nonzero sentinel the aborted read cannot produce, so a committed write changes the observed value. The refused poll read is a word- or byte-width abort event emitted before the exception event, and the vector fetch is the next tick. The return restores the saved status through the bank switch and sets the program counter to the retry target.

Presence is a labelled model. Unit zero and the `0x0F`/`0x8F` special buffer are present; `0xFF` means no selection and is idle, so a poll before any select reads normally; every other unit is absent. `machine_set_xbus_unit` overrides one unit for a control. Only the poll read of a selected absent unit aborts. Command reads and writes, the `0x10` READ path, unaligned and unmapped accesses, and a fetch from the poll window keep their existing terminal stops.

`AbortBits` at `0x03300020` latches bit 2 when the abort is entered. A zero write clears the latch and a nonzero write keeps the existing unmapped refusal.

The tracer reports the first identify, the first status-valid poll read, the first status response read, the first data-abort entry and the first data-abort return, once each. The abort entry and return are keyed on the explicit exception event, never on a fetch at the vector, so an authored jump to `0x10` prints no delivery line. The identify and status lines are keyed on the authored model and carry no firmware-derived command or status bytes. The command accumulator follows the machine: only an accepted command-window write appends and only a write to exactly the select register clears. When a command write precedes the aborting poll, the first poll read after the command is the refused one, so the `expansion-status` line carries `bus=abort` and no value.

Raised, pending and delivered are distinct. Raised is the sticky latch that `machine_raised_interrupts` reports; pending is the `0x03400040` level, cleared by a `0x03400044` write; delivered is an actual interrupt entry, which this phase does not perform. Identify raises bit 2 and nothing delivers it here. The data abort is an exception entry, not an interrupt delivery.

## Authored controls

The witness covers the `#8`, `#4` and `#0` returns, the no-written-status refusal, the shifted `MOVS pc, lr` refusal and the bank-leak return. It covers the abort entry state, a successful retry, a byte-width poll abort and retry, a post-indexed writeback abort, a re-abort when the handler changes nothing, the presence overrides, an unaligned poll read, a split budget, side-effect-free inspection, block and swap no-commit, and a terminal fetch from the poll window. It also covers the identify, status-valid, status-read, cursor, rollback, post-drain, the different-unit reselect-drop, the same-unit re-select retention on both select widths, eighth-byte, nonzero-unit identify rejection and unchanged `0x10` READ controls.

Every control fails when its guard is removed. Each plan summary records its guard-removal probes and the owning check for each. The two tracer controls are the `xbus-identify-refused` transcript (a refused command-window write must not append) and the `data-abort-status` transcript (the `expansion-status` line must render `bus=abort`).

## Limits and labelled assumptions

- The unit map is fitted, not measured. Unit zero and `0x0F`/`0x8F` are present and every other unit is absent; `0x8F` must stay present for the Phase 25 stock run.
- `0xFF` idle is an authored choice so a poll before any select stays a successful read.
- The trigger is the poll read of a selected absent unit. The stock access that first aborts is unmeasured; Phase 25 shows the truth and the trigger is not moved silently.
- Block and swap aborts are fail-closed: no destination, writeback or store is committed, which diverges from the data sheet for a late abort.
- Identify completes for selected unit zero only. Identify proper and real status bytes stay unclaimed; the twelve response bytes are authored from the public 1994 layout and their values are assumptions.
- The poll byte composer is an authored model. The bit positions are public-header facts; the exact composer value, the STAT_VALID meaning and the idle `0xFF` choice are assumptions.
- The zero-write clear of `AbortBits` and the bit-2 cause are assumptions. A nonzero clear convention would need its own named assumption.
- No board was measured and no stock firmware was run for this record.

## References

Design references: [Panasonic US FZ-1 technical guide](https://3dodev.com/_media/documentation/manuals/panasonic_fz-1_-_technical_guide_us.pdf), [Opera memory map](https://3dodev.com/documentation/hardware/opera/memory_mappings), [XBus notes](https://3dodev.com/documentation/hardware/opera/xbus), and [CD-ROM command table](https://3dodev.com/documentation/hardware/opera/cdrom). The public 1994 Portfolio OS headers and source (`clio.h`, `xbusdevice.c`) establish the poll bit positions and the identify layout; only facts were used and no code was copied. The ARM60 Data Sheet (Zarlink DS3553) establishes the exception vectors, banked registers and saved-status behavior.

The exact unit map, the abort trigger, the poll composer values, the identify response values and the clear convention are approximations where the references do not establish each detail. Authored evidence is not a stock run, a frontend launch, or a claim about real hardware.
