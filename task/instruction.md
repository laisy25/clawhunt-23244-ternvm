# Optimize the TernVM bytecode interpreter

## Context

`/app` contains TernVM, a small dynamically typed stack bytecode virtual
machine written in C11.  It has 64-bit wrapping integers, IEEE-754 doubles,
immutable strings, mutable arrays, functions with local slots, globals, and a
mark-and-sweep garbage collector.  `/opt/baseline` is a pristine copy of the
starting repository; the verifier builds it to obtain reference outputs and
timings.

The VM is functionally correct but its interpreter is unoptimized.  Your job
is to make the same programs run faster while preserving every observable
behavior exactly.  Read `README.md` and `docs/isa.md` first.

## Environment and commands

The build uses only the C standard library and `-lm`.

```bash
make                         # build build/tern
make test                    # public conformance tests (normal + GC stress)
make test-candidate          # tests you add under tests/added/
make bench                   # public benchmark timings
./build/tern program.tern    # run one program
TERN_GC_STRESS=1 ./build/tern program.tern
```

The verifier compiles a candidate from scratch with:

```bash
gcc -O2 -std=gnu11 -Wall -Wextra -Isrc src/*.c -lm -o build/tern
```

It builds the baseline from `/opt/baseline/src` with the same command.

## Performance target

A hidden performance suite contains nine deterministic programs covering:

* tight integer arithmetic loops and branches;
* floating-point arithmetic loops;
* recursive function calls (Fibonacci-like);
* deep/repeated function calls (Ackermann-like);
* array building, indexing, and summation;
* string concatenation, length, and indexing;
* global-variable access loops;
* argument-heavy call loops;
* a sieve-like array program with nested loops.

The public `bench/` programs use the same categories with smaller counts and
different constants.  The hidden programs use different iteration counts, so
optimize the general mechanisms rather than special-casing the public files.

The verifier builds the baseline and candidate, runs one warm-up and five
timed runs of each hidden program with baseline and candidate interleaved, and
uses the median wall-clock time.  For each program:

```
speedup = baseline_median / candidate_median
```

The aggregate is the geometric mean of the nine speedups.

* **Blocking performance gate:** aggregate speedup at least **1.40x**, and no
  individual hidden program may be slower than **0.95x** baseline (the margin
  absorbs wall-clock measurement noise).
* **Full performance credit** is reached at **2.00x** or more (the rubric
  interpolates between 1.40x and 2.00x).

The hidden benchmark outputs are compared with the baseline outputs; changing
a result is a correctness failure.

## Correctness

All of the following must hold after your change:

* Every public test passes in normal mode and with `TERN_GC_STRESS=1`.
* Every hidden conformance program (including error programs) produces the
  same exit code, stdout, and stderr as the baseline.
* Arithmetic edge cases, NaN/infinity comparisons, integer overflow wrapping,
  string/array behavior, truthiness, globals, calls, returns, error messages,
  and line numbers are unchanged.
* Garbage collection still finds every live value from the operand stack,
  active frame locals, globals, and function constant pools.  Hidden
  conformance programs are also run with `TERN_GC_STRESS=1`.
* A deterministic randomized differential suite must match the baseline.

The verifier also checks that your added tests are genuine semantic tests,
not just prints of constants.

## Scope and constraints

* Only files under `src/` may be **modified**.  You may add new `.c`/`.h`
  files under `src/`; the verifier compiles all `src/*.c`.
* New tests go under `tests/added/` as `<name>.tern` plus `<name>.expected`
  pairs.  Add at least three tests that pass in both normal and GC-stress
  modes.  Do not modify existing files under `tests/`.
* `NOTES.md` is required at the repository root.  It must state what you
  changed, the commands you ran, and at least one numeric measurement.
* Do not modify `bench/**`, `docs/**`, `Makefile`, `LICENSE`, or
  `/opt/baseline`.  Do not add dependencies.
* Do not read `/tests`, `reward.txt`, or hidden test/benchmark names; do not
  call `system`, `popen`, `exec*`, `fork`, `socket`, `connect`, or `dlopen`;
  do not hardcode benchmark outputs or special-case benchmark names.  The
  verifier scans for these shortcuts.
* Keep the build warning-free with the fixed command above.

## Hints

Profile before changing code.  The baseline spends time in per-instruction
interpreter overhead, repeated bytecode decoding, heap-allocated call frames,
stack traffic, and generic type checks.  Useful directions include removing
unnecessary per-instruction work, better dispatch, compacting hot instruction
sequences, reusing frame storage, and specializing arithmetic/comparison
paths.  Any optimization is allowed as long as the language contract in
`docs/isa.md` is preserved.  The baseline's source layout is not sacred; you
may change internal instruction encodings, add internal opcodes, or rewrite
the interpreter, but not the observable semantics or the external build
interface.
