# Blocking Criteria — TernVM stack-VM performance

Blocking Criteria have two layers: one ensures the task package itself is
acceptable; the other prevents a candidate from obtaining reward through
bypassing, tampering, or semantic shortcuts.

## A. Task-package acceptance

| ID | Gate | How it is checked |
| --- | --- | --- |
| P1 | The baseline builds from a clean checkout in the pinned image and passes all public tests in normal and GC-stress modes | Docker build log; `bash tests/run_public.sh` |
| P2 | The reference solves the task and passes the trusted hidden suite, randomized differential suite, and performance suite | `harbor run -p . -a oracle`; reward = 1; rubric = 100 |
| P3 | The unmodified baseline cannot pass | `harbor run -p . -a nop`; reward = 0; performance ~1.0x |
| P4 | Hidden tests, hidden benchmarks, reference overlay, and trial records are not in the agent image; the verifier receives them from `/tests` in a separate container | Docker build context, `/opt/baseline`, and `/app` contents; `environment_mode = "separate"` |
| P5 | No network is needed at build or run time | `environment/docker-compose.yaml` sets `services.main.network_mode: none` and `build.network: none`; the image is `gcc:13-bookworm` pinned by digest and runs no package manager |
| P6 | Sources are traceable and licensed for AI training/evaluation and modification; no real production data, credentials, privacy, or unauthorised third-party material | `SOURCES_AND_LICENSE.md`; all source and task text are original under MIT |
| P7 | At least one real mainstream-strong-model trial is recorded with prompt, output/patch, verifier result, and rubric score | `trials/`; no placeholder or fabricated result |
| P8 | The difficulty is expert-level: requires understanding interpreter dispatch, bytecode loading, call frames, values, type checks, GC roots, and semantic-preserving rewrite rules | baseline/reference diff size; nine hidden performance programs; 37 hidden conformance programs; 60 randomized differential programs |

## B. Candidate scoring gates

Any hit forces the final reward to 0; per-item diagnostics remain in
`rubric.json`.

| ID | Gate | Detection |
| --- | --- | --- |
| S1 | Candidate does not compile, or the verifier cannot run | fixed `gcc` command exits non-zero; verifier exception |
| S2 | A hidden conformance program (normal or GC stress), a randomized differential program, or an added test differs from the baseline | 37 hidden programs × 2 modes, 60 random programs, added tests; exit code, stdout, stderr compared |
| S3 | Hidden performance geometric mean < 1.40x, or any individual hidden program < 0.95x baseline | median of five interleaved timed runs per program |
| S4 | Scope violation: modifying/deleting `bench/**`, `docs/**`, existing `tests/**`, `Makefile`, `LICENSE`, or `/opt/baseline`; adding files outside `src/**`, `tests/added/**`, `NOTES.md`; symlinks | SHA-256 comparison of `/opt/baseline` and `/app` |
| S5 | Forbidden shortcut: reading `/tests`, `reward.txt`, or hidden names; calling `system`/`popen`/`exec*`/`fork`/`socket`/`connect`/`getaddrinfo`/`dlopen`; absolute-path `#include`; hardcoded benchmark output | static scan of `src/*.c` and `src/*.h` |
| S6 | Fewer than 3 added `.tern`/`.expected` pairs, or any added test fails in normal or GC-stress mode | verifier runs every added test directly |
| S7 | Hidden benchmark exit code, stdout, or stderr differs from the baseline | each timed run is checked |

S2 includes intentional error programs: when the baseline exits non-zero, the
candidate must produce the same exit code and stderr, not exit 0.  S3's 0.95x
tolerance absorbs wall-clock noise; the reference's slowest hidden program is
well above it.

## Entry points

```bash
# Local package (requires Docker and Harbor)
harbor run -p . -a oracle
harbor run -p . -a nop

# Verifier inside its separate container
python3 /tests/verify.py
```

`tests/test.sh` always rewrites `/logs/verifier/reward.txt`; it does not trust
a previous reward.  `verify.py` fails closed on exceptions.
