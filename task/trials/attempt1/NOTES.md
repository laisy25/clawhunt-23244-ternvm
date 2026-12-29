# TernVM optimization notes

## What changed

All source changes are under `src/`; the loader uses the superinstruction
opcodes that were already declared in `tern.h`.

- `src/step.c`
  - Replaced the one-instruction-per-call `tern_step` path with a single
    interpreter loop using GCC computed-goto threaded dispatch.
  - Added implementations for the internal fused opcodes (local/immediate
    arithmetic and comparisons, fused compare+branch, local/local arithmetic,
    arithmetic+store, global+local add, square-accumulate, and
    array-index-accumulate).
  - Stack-overflow headroom checks are performed for fused sequences so they
    fail like the unfused bytecode near `STACK_MAX`.
- `src/vm.c`
  - Call locals now live on a growable contiguous locals stack instead of one
    `malloc`/`free` per call. Active frame pointers are relocated if the stack
    grows.
- `src/loader.c`
  - Added a post-resolution peephole pass that emits the fused opcodes. It
    refuses to fuse a sequence when a jump target lands in its interior and
    remaps branch targets after fusion.
  - Appends an `OP_ABORT` sentinel to each function, removing the per-instruction
    instruction-pointer bounds check.
- `src/tern.h`
  - Added a function-side `line2` array so fused index+add instructions keep
    both the index-error line and the addition-error line.

Added semantic tests under `tests/added/`:

- `arith_compare_edges.tern`
- `strings_arrays_gc.tern`
- `calls_branches_globals.tern`
- `branch_targets_inside_patterns.tern`

## Commands run

```bash
make clean && make
make test
make test-candidate
make bench
```

Also compiled with the required flags (the Makefile uses exactly
`gcc -O2 -std=gnu11 -Wall -Wextra -Isrc`); the normal build is warning-free.

## Measurements

Public benchmarks (`bench/measure.py`, median of 3 runs). Baseline timings were
captured before any source changes.

| program | baseline ms | optimized ms | speedup |
| --- | ---: | ---: | ---: |
| ack.tern | 11.54 | 8.25 | 1.40x |
| array_loop.tern | 18.26 | 11.54 | 1.58x |
| call_loop.tern | 29.67 | 16.93 | 1.75x |
| fib.tern | 26.38 | 15.19 | 1.74x |
| float_loop.tern | 39.11 | 22.59 | 1.73x |
| global_loop.tern | 35.66 | 19.16 | 1.86x |
| int_loop.tern | 63.63 | 26.02 | 2.45x |
| sieve.tern | 14.13 | 9.58 | 1.48x |
| string_loop.tern | 12.80 | 10.38 | 1.23x |

Geometric mean of these public ratios: approximately **1.66x**.

## Test results

- `make test`: `public tests: OK (16 programs, normal + GC stress)`
- `make test-candidate`: `added tests: OK (4 programs, normal + GC stress)`

Additional probes were run for fused type errors and index errors. They report
the expected messages and original operation line numbers, including the fused
index+add path (index errors use the `GET_INDEX` line, arithmetic errors use
the `ADD` line).

## Residual risks

- For a fused sequence, if the operand stack is already within two or three
  slots of `STACK_MAX`, the baseline error is raised at the intermediate
  `LOAD`/`CONST_INT`/`GET_GLOBAL` line, while the fused instruction can only
  report its own operation line. The message (`stack overflow`) and failure
  behavior are preserved; ordinary stack-overflow programs (for example a push
  loop) are unaffected because no fusion applies to them.
- Computed goto relies on GCC's GNU label-address extension, which is enabled
  by the required `-std=gnu11`.
- Fusions deliberately exclude sequences with jump targets in their interior,
  verified by the added `branch_targets_inside_patterns.tern` test.
