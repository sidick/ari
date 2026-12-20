# Copperline times `add.l Dn,(An)+` far above `add.w Dn,(An)+`

Found on 20 December 2026 while looking for why the trackers cost ARI 11 to
12 points of the 68060/50 more than AHI 6 (`phase7.md`, "Where the time goes
beside stock AHI"). Not reported to Copperline yet; this is the material for
a report.

## What happens

On Copperline's 68060 a long added to memory takes about 13 CPU clocks more
than a word added to memory, or than the same long loaded, added and stored
by three instructions. On its 68030 the long is 6 clocks above the word. A
real 68060 does `add.l Dn,(An)+` in one cycle when the line is in its data
cache; volamos times the long and the word alike on both CPUs.

## How to reproduce

`bench/memop` (built with the Amiga build, `build/amiga/bench/memop`): loops
of 1024 single operations over a buffer, 2000 passes each, timed with
`ReadEClock`, printed as CPU clocks an operation in hundredths, taking the
CPU for 50 MHz. Each figure includes the loop's own `subq.l #1,d1` and
`bne.s`; `empty` is the loop with `add.l d0,d0` in the operation's place.

```sh
scripts/machine build corpus-060 && scripts/machine run corpus-060 ARI:amiga/bench/memop
scripts/machine build bench-030  && scripts/machine run bench-030  ARI:amiga/bench/memop
volamos --cpu 68060 --clock-mhz 50 --cache build/amiga/bench/memop
volamos --cpu 68030 --clock-mhz 50 --cache build/amiga/bench/memop
```

The machines: A1200 model, Kickstart 47.111, accelerator RAM at 0x08000000
(where the buffer is: its address is printed), `--cpu-clock 50 --no-jit`,
caches on (the default; AmigaOS enables them). Copperline at commit
`43d51fd1`.

## Figures

CPU clocks an operation:

| Name | Operation | Copperline 68060 | volamos 68060 | Copperline 68030 | volamos 68030 |
| --- | --- | ---: | ---: | ---: | ---: |
| `empty` | `add.l d0,d0` | 2.04 | 2.03 | 11.22 | 10.04 |
| `addl` | `add.l d0,(a1)+` | 15.21 | 2.03 | 23.43 | 13.04 |
| `addw` | `add.w d0,(a1)+` | 2.04 | 2.03 | 17.31 | 13.04 |
| `addw2` | `add.w d0,(a1)+; addq.l #2,a1` | 3.06 | 2.03 | 19.34 | 15.04 |
| `split` | `move.l (a1),d2; add.l d0,d2; move.l d2,(a1)+` | 4.07 | 3.03 | 21.39 | 17.05 |
| `storel` | `move.l d0,(a1)+` | 2.04 | 2.03 | 13.24 | 10.04 |
| `readl` | `add.l (a1)+,d0` | 2.04 | 2.03 | 15.28 | 13.04 |
| `addl16` | `add.l d0,(a1); lea 16(a1),a1` | 15.20 | 3.03 | 27.46 | 17.04 |
| `addl+2` | `addl` with the buffer 2 bytes off a longword | 15.20 | 5.03 | 23.41 | 17.04 |

So on the 68060 the long read and the long write each cost nothing over the
empty loop (`readl`, `storel`), the two as separate instructions cost 2
clocks (`split`), and the two in one instruction cost 13. One long a cache
line (`addl16`) costs the same as four, so it is not the line being refilled
after the write.

In a real loop: ARI's `ari_mix_s8_mono_nearest_asm`, four frames unrolled,
41 instructions a pass, took 10.65 colour clocks a pass (149 CPU clocks,
37.3 a frame) by breakpoints at the loop's top on the emulator's own clock;
the eight `add.l d0,(a1)+` in it are sampled at 1.000 colour clock (14 CPU
clocks) each, every time. Stock AHI 4.18's loop for the same voice, with
`add.w d7,(a4)+`, took 11.5 CPU clocks a frame.

## What was read in Copperline's source, and what was not found

Read for behaviour (`src/cpu.rs`, `src/bus.rs`, `src/cache.rs`,
`src/profile/samples.rs`); the cause was not found.

- Accelerator RAM is billed by `bill_external_access(size)`, which calls
  `Bus::cpu_external_access(words)`: 4 CPU clocks a word (`dbg_ext_cck_x100`
  200), carried in hundredths, the chipset advanced by whole colour clocks
  and the same clocks credited to `cpu_bus_overlap_clocks`.
- The instruction's own charge is `charge_cpu_clocks_less_bus_overlap(cycles)`:
  the core's cycles less that overlap, saturating.
- A long read and write in one instruction is 16 clocks of access, which is
  more than one colour clock at 50 MHz (14 clocks); a word's is 8, a single
  long access 8. That the cost appears only when one instruction's accesses
  pass a whole colour clock, and is then exactly one colour clock, suggests
  the carry and the overlap credit between them, but this was not followed
  to the end.
- The data cache is write-through and a write that hits invalidates the
  entry (`invalidate_write`), on every CPU model. A 68030 and a 68060 both
  update the cached entry on a write hit. This makes every accumulate into
  a buffer miss on its read, for words as for longs, so it is not this
  fault, but it is worth a line in the same report.

## Also seen: the profiler's clocks

In a sample's metadata row (total, instruction, bus wait), on a 68060
machine nearly every instruction with a memory operand in accelerator RAM
has a total of exactly 1.000 colour clock, most of it counted as chip-bus
wait, and the totals of a 25-frame capture come to 118% and 128% of 25
frames. The instruction clocks summed are the machine's busy share as an
idle-loop counter in the guest measures it (34.8% both ways for one
capture, to 0.6 of a point for three). `scripts/perf` weighs by the
instruction clocks for that reason.

## What it means for ARI

Every mix loop adds a long to the 32-bit accumulator twice a frame, so
figures taken under Copperline overstate ARI's mixing on both CPUs: about 7
points of HippoPlayer's 35 on the 68060/50. ARI's loops are left as they
are (Simon, 20 December 2026): splitting the add would suit the emulator
and cost a real 68060 a cycle or two. When Copperline is fixed, rerun
`bench/memop`, `scripts/perf corpus` and the gate figures, and correct
`phase7.md`.
