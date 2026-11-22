# box86 (vendored subset)

Upstream: https://github.com/ptitSeb/box86, commit `bb716a2a6576cc06da811bf55e31e2f6f03b7596`, MIT (see `LICENSE`).

Only the x86 interpreter (`emu/`), the ARM dynarec (`dynarec/`), `custommem.c`, `rbtree.c` and the headers
they include are here, at their upstream paths below `src/`. The ELF loader, library wrappers, signal
handling and everything else Linux-specific are left out; `src/xp_box86.c` supplies the few symbols they
would have provided.

Local changes are in `onvita.patch` (`diff -u` of each changed file against upstream; every hunk is marked
`OnVita` in the source, except the `XP_TARGET` uses in `emu/x86run.c`, whose definition is marked):

- Vita: `sigjmp_buf` like Android (`emu/x86emu_private.h`, `dynarec/dynarec.c`, `dynarec/dynablock.c`);
  translated code comes from the Vita VM block, mutexes are initialised before the first allocation, no
  `dlfcn.h` (`custommem.c`; `emu/x86run_private.c` uses the `dladdr` fallback from `src/vita/compat.h`);
  `CancelBlock` prototype matches its definition (`include/dynarec_arm.h`).
- Memory: `MAX_INSTS` 32760 -> 2048 (`include/dynarec_arm.h`, `dynarec/dynarec_arm_pass.c` ends a block there),
  which shrinks the dynarec's static pass state from 7.3 MB to 0.46 MB.
- Faults without host signals: divide errors (including `AAM 0` and `IDIV` overflow) raise through `emit_div0`;
  the dynarec calls `arm_ud` instead of executing `UDF` and raises every `INT 3`; `DynaRun` leaves when the
  longjmp from a failure arrives.
- `dynarec/dynarec.c`, `dynarec/dynablock.c`: an address outside declared guest code is a call into the
  host (`xp_left_guest_code`), never translated or interpreted.
- Interpreter fixes found by `test/insn` against a real x86 CPU: flags after zero-count shifts and `SHLD`/`SHRD`,
  `SAHF` overflow flag, `AAM` zero flag, `FXAM` of double denormals, `FPREM`/`FPREM1`, `FICOM` m16, `PSIGND`,
  `PSRAW`/`PSRAD` large counts, `MIN`/`MAX` operand order, float-to-int range checks.
- Dynarec fixes: downward `REP MOVS`, packed shifts by a register count, `UNPCKHPD` from memory, carry flag of
  `SAR` by 1 on bytes and words, adjust flag of `SBB` with a small immediate.
- `emu/x86run.c`: the interpreter routes entry and CALL/JMP/RET targets through the same `xp_left_guest_code`
  handler as the dynarec (`XP_TARGET`), not sequential instructions.
