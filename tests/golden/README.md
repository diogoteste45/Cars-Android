# Native golden vectors (synthetic only)

The x86-64 reference executes the exact instruction bytes from the three fixture tables using inline assembly, FXSAVE/FXRSTOR and a private SIGFPE reference handler. Generated code is tested separately, including explicit guest #DE on both x64 and ARM64. No Cars executable or game-derived code is used.

- Files: alu.jsonl.gz, sse.jsonl.gz, x87.jsonl.gz. Each JSONL record contains input `i`, hardware result `o`, mnemonic, flags mask and (x87) status mask. SSE stores all eight XMM registers and MXCSR, x87 stores exact 80-bit significand/exponent, physical tag bitmap, TOP, CW and status. Use the same serialized files on both architectures.
- Flags: arithmetic and MOV/SSE preserve/define all six status flags (0x8d5). MUL/IMUL: CF/OF only (0x801). DIV/IDIV: all arithmetic flags undefined (0); #DE has unchanged guest registers/memory. SHLD/SHRD: count zero 0x8d5; count one 0x8c5 (AF undefined); larger defined counts 0x0c5 (AF/OF undefined). Count after &31 greater than operand size is architecturally undefined and excluded. x87 compares ALL six flags for FCOMIP/FUCOMIP. Status masks cover TOP, sticky exceptions, defined comparison bits, C2 for range reduction and C1 for rounded arithmetic. Unmasked FP exceptions are not generated yet.
- Native vector generation is independent of the recompilation implementation. ARM64 x87 now has an initial SoftFloat ext80 backend for basic arithmetic, comparison, conversion and FRNDINT. Remaining transcendental/FSCALE traps and any divergences must fail the strict replay, not silently pass. Existing Unicorn suite remains for legacy instructions/32-bit segment and control flow not yet covered here.
- Generation: python3 tests/native_vectors.py generate tests/golden
- Replay: python3 tests/native_vectors.py replay tests/golden --runner build/codegen_run
- Do not regenerate golden files on ARM. Only trusted x64 generation can update them. The CI publishes a read-only copy and attempts a normal, non-force commit only for an explicit [native-golden] push to the private development branch.

BT/BTS/BTR/BTC: CF and preserved ZF mask 0x41; other arithmetic flags undefined. Register bit offsets wrap; memory register offsets use signed indexing. LOCK-prefixed forms remain unsupported. CMPPS/CMPSS/CMPPD: all eight predicates and unchanged EFLAGS, MXCSR checked.
