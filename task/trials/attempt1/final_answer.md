# Trial attempt 1 — model closing message

Completed the TernVM optimization trial inside the project directory.

## Changes

- **Interpreter (`src/step.c`)**
  - Replaced per-instruction function calls with a single computed-goto
    interpreter loop.
  - Implemented the predeclared fused opcodes: local/immediate arithmetic and
    comparisons, compare+branch, local/local arithmetic, arithmetic+store,
    global+local add, square-accumulate, and array-index-accumulate.
  - Added headroom checks for fused sequences near `STACK_MAX`.

- **Calls (`src/vm.c`)**
  - Replaced per-call `malloc`/`free` of locals with a growable contiguous
    locals stack; frame pointers are relocated on growth.

- **Loader (`src/loader.c`)**
  - Added a post-resolution peephole pass that emits fused opcodes.
  - Fusions are skipped when a jump targets the interior of a sequence, and
    branch targets are remapped after fusion.
  - Appended an `OP_ABORT` sentinel to each function, removing the
    per-instruction instruction-pointer bounds check.

- **Header (`src/tern.h`)**
  - Added a function-side `line2` table so fused index+add retains both the
    index-error and arithmetic-error source line.

- **Tests (`tests/added/`)**
  - `arith_compare_edges.tern`
  - `strings_arrays_gc.tern`
  - `calls_branches_globals.tern`
  - `branch_targets_inside_patterns.tern`
  - All four have `.expected` files and pass both normal and
    `TERN_GC_STRESS=1`.

- **`NOTES.md`** added with changes, commands, measurements, and risks.

## Public benchmark medians

Baseline was captured before any source changes; optimized values are from the
final clean build.

| program | baseline ms | optimized ms | speedup |
|---|---:|---:|---:|
| ack.tern | 11.54 | 8.25 | 1.40x |
| array_loop.tern | 18.26 | 11.54 | 1.58x |
| call_loop.tern | 29.67 | 16.93 | 1.75x |
| fib.tern | 26.38 | 15.19 | 1.74x |
| float_loop.tern | 39.11 | 22.59 | 1.73x |
| global_loop.tern | 35.66 | 19.16 | 1.86x |
| int_loop.tern | 63.63 | 26.02 | 2.45x |
| sieve.tern | 14.13 | 9.58 | 1.48x |
| string_loop.tern | 12.80 | 10.38 | 1.23x |

**Geometric mean of public speedups: approximately 1.66x.**

## Final verification

Executed:

```bash
make clean && make && make test && make test-candidate && make bench
```

Results:

- Build with `-O2 -std=gnu11 -Wall -Wextra -Isrc`: **warning-free**
- `make test`: `public tests: OK (16 programs, normal + GC stress)`
- `make test-candidate`: `added tests: OK (4 programs, normal + GC stress)`
- All public benchmarks produced correct outputs and were faster; none
  regressed.

## Residual risks

- Near `STACK_MAX`, a fused sequence may report its own operation line for a
  stack overflow instead of the baseline's intermediate
  `LOAD`/`CONST_INT`/`GET_GLOBAL` line. Message and failure behavior are
  preserved; ordinary push-loop overflow programs are not fused.
- Computed goto depends on GCC's GNU label-address extension, which is allowed
  by the required `-std=gnu11`.
- No hidden tests were available or run; only the public and newly added
  suites were verified.
