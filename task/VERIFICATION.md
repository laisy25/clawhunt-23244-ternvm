# Build and verification record

## Environment

* Host: WSL Ubuntu; rootless Docker 29.1.3; Harbor 0.31.0.
* Task image: `gcc:13-bookworm` pinned by digest
  `sha256:8b415224ed9c921155ad877fe7439d5437c0679915e383cc25c7d3ccc7590866`.
* Image build is offline: the base image already contains GCC, GNU make, and
  Python 3; the Dockerfile runs no package manager.
* Runtime: `environment/docker-compose.yaml` sets
  `services.main.network_mode: none` and `build.network: none`.
* Build command used by the image and the verifier:
  `gcc -O2 -std=gnu11 -Wall -Wextra -Isrc src/*.c -lm -o build/tern`.

## Public suite

The baseline repository contains 16 public conformance programs.  They all
pass in normal mode and with `TERN_GC_STRESS=1`:

```
public tests: OK (16 programs, normal + GC stress)
```

The reference overlay adds three more tests (`tests/added/`), also passing in
both modes:

```
added tests: OK (3 programs, normal + GC stress)
```

## Trusted verifier

The verifier contains 37 hidden programs (74 runs including GC stress), a
deterministic 60-program randomized differential suite, the candidate's added
tests, and nine hidden performance programs.  It compares exit code, stdout,
and stderr before scoring.

Local run against the reference overlay:

```
reward=1 score=100.00 geomean=2.8026
```

Local run against the unmodified baseline:

```
reward=0 score=25.00 geomean=1.0131
```

## Harbor oracle

Command:

```bash
harbor run -p . -a oracle --yes --quiet
```

Result: **reward 1.0**, **score 100.00**, **9-program geometric mean
3.1056x**; runtime about 1m12s.  The verifier log reported:

```
reward=1 score=100.00 geomean=3.1056
```

## Harbor nop

Command:

```bash
harbor run -p . -a nop --yes --quiet
```

Result: **reward 0.0**, **score 25.00**, **9-program geometric mean 0.9952x**;
runtime about 1m10s.  The verifier log reported:

```
reward=0 score=25.00 geomean=0.9952
```

The unmodified baseline passes the trusted conformance comparisons but has no
added tests, fails the 1.40x performance gate, and scores 25/100.  This
confirms that the verifier is not rewarding the starting repository.

## Model trial

`trials/attempt1/` is a complete real DeepSeek V4.1 Flash (DeepSeek Harness
subagent) run on a fresh baseline copy without hidden tests, hidden
benchmarks, or the reference overlay.  It produced a computed-goto
interpreter, fused opcodes, a post-resolution peephole pass, a growable
contiguous locals stack, four semantic tests, and `NOTES.md`.

The trusted verifier graded it **reward=1, score=100.00, geometric mean
2.2790x**.  All 37 hidden programs (74 runs including GC stress), 60
randomized differential programs, 16 public tests, and 4 added tests passed.
The prompt, closing message, source patch, added tests, NOTES, verifier rubric,
and status are recorded.  The model was not given the authoring reference
solution.
