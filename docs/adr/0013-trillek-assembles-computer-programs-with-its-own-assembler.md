# Trillek assembles Computer programs with its own assembler

Programs that ship with Trillek, such as a Computer's boot ROM or a program on a disk, are assembly built into images
that the pinned vcomputer runs. Trillek will build them with an assembler of its own that targets both of vcomputer's
CPUs, the TR3200 and the DCPU-16N. Its test is that it reproduces vcomputer's shipped example images (`asm/tr3200/*.ffi`
and `asm/dcpu16n/hello.ffi`, with their `.lst` listings) byte for byte, and that its output runs on vcomputer's cores.

For the DCPU-16N there's nothing to adopt. It is DCPU-16 1.7's encoding with `HWW`/`HWR` in place of
`HWN`/`HWQ`/`HWI` and an added `BSR`, stored little-endian. DCPU-16 assemblers (the archived DCPUToolchain among them)
target 1.7 without those instructions and usually write words big-endian. Its one shipped example is thin evidence, so
DCPU-16N output is also checked by running programs on vcomputer's DCPU-16N core.

For the TR3200, neither existing assembler can meet that test without conditions:

- **WaveAsm** (Perl, ISC), the assembler the examples' syntax was written for, produces images that don't run. Its
  instruction-set file writes each word big-endian and encodes immediates in a layout vcomputer doesn't decode
  (`MOV %r8, 0x789` comes out as `0x40A1E201`, not `0x40A00789`), so every image halts on `SLEEP` at its first
  instruction.
- **vasm**'s TR3200 module encodes like vcomputer except for absolute `JMP`/`CALL` with a short immediate. TR3200 spec
  v0.4.2 stores the address divided by 4 (`%pc = Imm << 2`). vcomputer follows it, but vasm doesn't divide, so `jmp
  label` lands at four times the address. vasm's license also allows non-commercial use only, and redistribution of
  unmodified copies only, which would bind every Trillek release to it.

An assembler of our own has neither problem, takes the examples' syntax, and can follow vcomputer where vcomputer and
the spec disagree. vcomputer is the machine programs run on. One case: vcomputer shifts a 32-bit `JMP`/`CALL` literal,
which the spec says not to, so programs use the short form.

Until it exists, Phase 6 builds its programs with vasm, unmodified, jumping and calling to labels only with
`rjmp`/`rcall`. Those images are kept as built, so the stopgap leaves nothing in the game that depends on vasm.

## Considered options

- **vasm with the `rjmp`/`rcall` rule for good**: rejected. The rule is easy to trip, SmallerC (a C compiler that
  targets vasm) would emit the broken jumps, and the license limit stays.
- **vasm patched** (`val >>= 2` for opcodes 0x25/0x26 short immediates): rejected for Trillek's build. A modified vasm
  can't be redistributed. The fix is worth sending upstream, since the spec backs it, and would let vasm and SmallerC
  be used for experiments.
- **WaveAsm with a fixed instruction-set file**: rejected. It means taking over an unmaintained Perl tool and adding a
  second language to the build. Its `dcpu16n.isf` wasn't checked, since the TR3200 failure already rules the tool out.
- **A separate DCPU-16 assembler for the DCPU-16N**: rejected. It would need the `HWW`/`HWR`/`BSR` changes and a
  little-endian output anyway, and a second toolchain for a CPU no Part type uses yet (backlog 39).

## Consequences

- Each new instruction form the assembler learns is checked against a shipped example that uses it, or by running a
  program on vcomputer's core in a test.
