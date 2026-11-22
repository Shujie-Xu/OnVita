# box86 (vendored subset)

Upstream: https://github.com/ptitSeb/box86, commit `bb716a2a6576cc06da811bf55e31e2f6f03b7596`, MIT (see `LICENSE`).

Only the x86 interpreter (`emu/`), the ARM dynarec (`dynarec/`), `custommem.c`, `rbtree.c` and the headers
they include are here, at their upstream paths below `src/`. The ELF loader, library wrappers, signal
handling and everything else Linux-specific are left out; `src/xp_box86.c` supplies the few symbols they
would have provided.

Local changes are in `onvita.patch` (seven files):

- `emu/x86emu_private.h`, `dynarec/dynarec.c`, `dynarec/dynablock.c`: Vita uses `sigjmp_buf` like Android.
- `include/dynarec_arm.h`: `CancelBlock` prototype matches its definition.
- `custommem.c`: translated code is allocated from the Vita VM block; the mutexes are initialised before
  the first allocation. Vita lacks `dlfcn.h` and skips the `dlsym` call.
- `emu/x86run_private.c`: Vita uses the existing `dladdr` fallback from `src/vita/compat.h`.
- `dynarec/dynarec.c`, `dynarec/dynablock.c`: an address outside declared guest code is passed to
  `xp_left_guest_code` for host dispatch.
- `emu/x86run.c`: routes interpreter entry and CALL/JMP/RET targets through the same
  `xp_left_guest_code` handler as the dynarec fallback, not on sequential instructions.
