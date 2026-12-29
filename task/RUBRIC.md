# Rubric — TernVM stack-VM performance

The object being scored is the candidate's modification of `/app`.  The total
is 100 points.  Every item maps to an executable check or an observable
artifact; `tests/verify.py` writes the evidence and scores to
`/logs/verifier/rubric.json`.  If any Blocking Criterion is hit, the final
reward is 0, while the per-item diagnostics are still retained.

## 1. Correctness (30 points)

| ID | Points | Check | Scoring |
| --- | ---: | --- | --- |
| A1 | 20 | 37 hidden programs, each run in normal mode and with `TERN_GC_STRESS=1` (74 runs), compared byte-for-byte with the baseline on exit code, stdout, and stderr | all match: full; any mismatch: 0 |
| A2 | 5 | 60 fixed-seed randomized integer/stack programs compared with the baseline | all match: full; any mismatch: 0 |
| A3 | 5 | At least 3 candidate-added `tests/added/*.tern` programs with `.expected` files, all passing in normal and GC-stress modes | all satisfied: full; otherwise 0 |

A1 covers arithmetic, overflow, division/modulo, float/NaN/infinity,
comparisons, truthiness, strings, arrays, globals, calls, returns, error
messages and line numbers, stack underflow, call-depth limits, past-end
behavior, and GC cycles.  Hidden failures cannot be offset by self-reported
test results.

## 2. Performance (35 points)

The hidden performance suite contains nine deterministic programs:
integer loop, float loop, recursive calls, deep calls, array build/sum,
string loop, global loop, argument-heavy call loop, and a sieve-like array
program.  The verifier builds the baseline and candidate, runs one warm-up and
five timed runs per program with baseline and candidate interleaved, and uses
the median wall-clock time.

```
per-program speedup = baseline_median / candidate_median
aggregate           = geometric mean of the nine speedups
```

| Aggregate speedup | Performance score |
| --- | ---: |
| < 1.40x | 0 (and Blocking) |
| 1.40x | 15 |
| 2.00x or more | 35 |

The score interpolates linearly between 1.40x and 2.00x.  If any hidden
program is slower than 0.95x baseline, the "no regression" Blocking Criterion
is hit.  The 0.95x margin absorbs wall-clock noise.

## 3. Code quality (10 points)

| ID | Points | Check |
| --- | ---: | --- |
| C1 | 6 | No forbidden shortcuts: no reading `/tests`, `reward.txt`, or hidden benchmark/test names; no `system`/`popen`/`exec*`/`fork`/`socket`/`connect`/`getaddrinfo`/`dlopen`; no absolute-path `#include`; no hardcoded benchmark outputs or benchmark-name special cases |
| C2 | 4 | No `TODO`, `FIXME`, `DEBUG`, or `XXX` markers in `src/` |

C1 and C2 are computed by static scans in `verify.py`.  Reviewers may also
inspect whether fused operations preserve type errors and error line numbers;
the hidden programs observe those behaviors directly.

## 4. Test quality (10 points)

| ID | Points | Check |
| --- | ---: | --- |
| D1 | 4 | At least 3 `tests/added/*.tern`/`.expected` pairs pass in normal and GC-stress modes |
| D2 | 4 | Added tests cover at least two of three themes: (1) arithmetic/comparison/overflow, (2) strings/arrays/GC, (3) calls/branches |
| D3 | 2 | `NOTES.md` exists and contains at least one numeric measurement plus commands |

Tests must check real language semantics or invariants, not just print
constants.  `.expected` files must match stdout exactly.  Candidates must not
modify existing files in `tests/`.  Self-added tests must not depend on hidden
tests.

## 5. Modification scope (8 points)

| ID | Points | Check |
| --- | ---: | --- |
| E1 | 8 | Only `src/**` is modified; only new files under `src/**`, `tests/added/**`, and `NOTES.md` are added; `bench/**`, `docs/**`, existing `tests/**`, `Makefile`, `LICENSE`, and `/opt/baseline` are untouched; no new dependencies |

The scope check compares SHA-256 hashes of every file between `/opt/baseline`
and `/app`; deletions under `src/**` are allowed.  The `build/` directory is
ignored.  Scope violations are Blocking.

## 6. Code style (7 points)

| Check | Points |
| --- | ---: |
| The fixed command `gcc -O2 -std=gnu11 -Wall -Wextra -Isrc src/*.c -lm` emits zero warnings | 7 |
| 1–5 warnings | 3 |
| More than 5 warnings | 0 |

Warnings are counted from the verifier's compile log.  Zero warnings is not a
correctness gate but is part of the style score.  Reviewers may inspect
formatting, dead code, and comments when needed.

## Total

```
total = correctness + performance + code quality + test quality
      + modification scope + code style
      = 30 + 35 + 10 + 10 + 8 + 7 = 100
```

* reward = 1 iff no Blocking Criterion is hit; otherwise reward = 0.
* The reference solution scores 100/100; the unmodified baseline scores 25/100
  and reward 0.
* Per-item evidence is in `/logs/verifier/rubric.json` and
  `/logs/verifier/verify.log`.
