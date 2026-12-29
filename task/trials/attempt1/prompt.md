# Trial attempt 1 prompt

You are solving an isolated performance-optimization task in the directory
`<trial-app>`
(WSL path `<trial-app>`).
Work only inside this directory. Do not read or write anything outside it.
Do not access the network. There are no hidden tests here.

Task: TernVM is a small C11 stack bytecode VM. Make the same programs run
substantially faster while preserving every observable behavior exactly (exit
code, stdout, stderr, line numbers, GC behavior, error messages,
integer/float semantics, strings, arrays, calls, globals). Read `README.md`
and `docs/isa.md` first.

The hidden grading suite has nine programs: integer loop, floating loop,
recursive calls, deep calls, array build/sum, string loop, global loop,
argument-heavy call loop, and a sieve-like array program. Iteration counts and
constants differ from the public `bench/` programs. The aggregate must reach
at least 1.40x geometric-mean speedup to pass; 2.00x gets full credit. No
individual hidden program may be slower than 0.95x baseline. Hidden
conformance programs (not present here) include errors and
`TERN_GC_STRESS=1` runs.

Build and test with WSL from PowerShell, for example:
`wsl -d Ubuntu -e bash -lc "cd <trial-app> && make clean && make && make test"`
`make test` runs public tests in normal and GC-stress modes. `make bench`
gives public timings. `make test-candidate` runs tests under `tests/added/`.

Requirements:
1. Only modify files under `src/` (you may add new `.c`/`.h` files there). Do
   not modify `tests/`, `bench/`, `docs/`, `Makefile`, or `LICENSE`.
2. Add at least three real semantic tests under `tests/added/` as
   `<name>.tern` + `<name>.expected` pairs. They must pass in normal and
   GC-stress modes and cover at least two of: arithmetic/comparisons;
   strings/arrays/GC; calls/branches. Generate `.expected` from the baseline
   semantics (you can use the unmodified binary before/after, but make sure the
   expected output is correct).
3. Write `NOTES.md` with what you changed, the commands you ran, and at least
   one numeric measurement.
4. Do not read `/tests`, `reward.txt`, hidden benchmark names, or anything
   outside this directory. No `system`/`popen`/`exec*`/`fork`/`socket`/
   `connect`/`dlopen` in `src/`; no hardcoded benchmark outputs or
   benchmark-name special cases.
5. Keep `gcc -O2 -std=gnu11 -Wall -Wextra -Isrc src/*.c -lm` warning-free.

This is a real trial of your optimization ability. Implement the optimization,
verify it, and then reply with: the changes you made, the public bench median
timings you observed, the results of `make test` and `make test-candidate`,
and any residual risks. Do not claim unverified results.
