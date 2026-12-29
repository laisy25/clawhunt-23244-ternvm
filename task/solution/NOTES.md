# Reference optimization notes

The reference replaces the baseline's per-instruction `tern_step` call with a
single computed-goto dispatch loop in `vm.c`.  It keeps the instruction
pointer and operand-stack pointer in registers across dispatches and removes
the baseline's cross-translation-unit call on every instruction.

The loader runs a multi-pass peephole pass after symbol resolution.  The pass
is semantics-preserving and skips any pattern whose interior is a jump target.
It:

* folds constant arithmetic, comparisons, `NOT`, `NEG`, `LEN`, and string
  `GET_INDEX` where the result is fully determined;
* fuses local/immediate arithmetic and comparisons, local/local arithmetic,
  global accumulation, and local update patterns;
* fuses common comparison + conditional-branch pairs into one jump;
* fuses array-sum-into-local and local-accumulation patterns into single
  superinstructions;
* allocates a sentinel `OP_ABORT` at the end of every function so a fall-through
  reports the same "execution ran past end of function" error as the baseline.

Call frames no longer allocate a heap block per call.  Frame local slots are
carved from one preallocated pool; return restores the pool top.  Fused
arithmetic and comparison opcodes inline int/int and number paths and only
fall back to the shared generic helpers for strings and errors.  Error lines
are preserved, including for the fused multiply/add and index/add patterns
(the two source lines are packed into the instruction operand).

Reference architecture: `src/loader.c` (parser, resolver, peephole),
`src/vm.c` (computed-goto interpreter, fused opcodes), `src/object.c`
(mark-sweep collector), `src/value.c` (values and formatting).  `src/step.c`
is deleted because its interpreter step is superseded.

## Measured results

Local host, `gcc -O2 -std=gnu11 -Wall -Wextra -Isrc src/*.c -lm`:

* 37 hidden conformance programs in normal and `TERN_GC_STRESS=1` modes:
  identical exit code/stdout/stderr to the baseline.
* 60 deterministic random arithmetic programs: identical.
* 3 added tests: pass in both modes.
* nine hidden performance programs, one warm-up plus five interleaved runs,
  median wall clock: Harbor oracle geometric-mean speedup **3.1056x** (local
  host run about 2.34x; individual host speedups ranged from about 1.56x to
  3.28x).

Harbor oracle/nop numbers are recorded in `VERIFICATION.md` at the task root.
