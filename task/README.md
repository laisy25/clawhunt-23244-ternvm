# TernVM bytecode-interpreter optimization task

Public delivery repository:
<https://github.com/laisy25/clawhunt-23244-ternvm> (MIT).

A Harbor-format, expert-level performance-optimization task.  The agent starts
from a small C11 stack bytecode VM with 64-bit wrapping integers, IEEE-754
doubles, immutable strings, mutable arrays, functions, globals, and a
mark-and-sweep collector.  It must make the VM faster while preserving the
language, error behavior, GC, and output exactly.

## Layout

```
task.toml                 Harbor config (separate verifier)
instruction.md            task statement shown to the agent
environment/
  Dockerfile              gcc:13-bookworm pinned by digest; no network at build
  docker-compose.yaml     main.network_mode: none; build.network: none
  repo/                   pristine baseline TernVM repository
solution/
  solve.sh                oracle: copies the reference overlay into /app
  src/                    reference C sources
  tests/added/            three reference tests with expected output
  NOTES.md                reference implementation notes and measurements
tests/
  test.sh                 verifier entry point
  verify.py               trusted conformance, randomized-diff, and timing verifier
  hidden/                 37 hidden conformance/error programs
  bench/                  9 hidden performance programs
trials/                   real model-trial prompt, patch/output, and results
RUBRIC.md                 scoring rubric (code quality, tests, scope, style)
BLOCKING_CRITERIA.md      package-level and solution-level blocking gates
SOURCES_AND_LICENSE.md    provenance, MIT license, authorization
VERIFICATION.md           build, Harbor oracle/nop, and model-trial record
LICENSE                   MIT
```

## Run

```bash
# builds the image, applies the reference, and runs the trusted verifier
harbor run -p . -a oracle

# the unmodified baseline must fail
harbor run -p . -a nop

# inside the agent/verifier container
make test
make test-candidate
make bench
```

## Verified status (2026-12-30)

* The baseline image builds offline and all public tests pass in normal and
  `TERN_GC_STRESS=1` modes.
* The trusted verifier holds 37 hidden programs (74 runs including GC stress),
  60 deterministic randomized programs, the candidate's added tests, and 9
  hidden performance programs.
* Harbor oracle: reward **1.0**, rubric **100/100**, 9-program geometric-mean
  speedup **3.1056x** (verifier log).
* Harbor nop: reward **0.0**, rubric **25/100**, geometric mean **0.9952x**.
* Local verifier against the reference overlay: reward 1, score 100,
  geometric mean **2.8026x**.
* A real model trial is recorded under `trials/attempt1/` (prompt, closing
  message, source/tests patch, verifier result, rubric score).  The DeepSeek
  V4.1 Flash run graded reward 1, score 100/100, geometric mean 2.2790x.
* The agent image is built from `environment/` only and contains no hidden
  tests, reference overlay, or trial records; the trusted verifier runs in a
  separate container with `/tests` injected.

## Trusted verifier behavior

The agent image contains only the baseline repository, its public tests, and
public benchmarks.  The verifier runs in a separate container: it receives the
candidate `/app` artifact, compiles baseline from `/opt/baseline/src` and
candidate from `/app/src` with the fixed
`gcc -O2 -std=gnu11 -Wall -Wextra` command, copies hidden programs to neutral
temp names, compares exit code, stdout, and stderr, runs the randomized
differential suite, checks added tests, scans for forbidden shortcuts, and
measures interleaved median timings.  It writes
`/logs/verifier/reward.txt` and `/logs/verifier/rubric.json`.

## Provenance and license

All original material is MIT-licensed and was written for this order.  No
third-party code, data, credentials, or personal information is included.  The
runtime image is the public `gcc:13-bookworm` image by digest; the build needs
no network.  See `SOURCES_AND_LICENSE.md` and `VERIFICATION.md`.
