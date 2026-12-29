# Trial attempt 1 — completed

* Model / route: DeepSeek Harness subagent; runtime identifier
  `deepseek-v4.1-flash-agent` (provider `my`, model `my`).
* Date: 2026-12-30.
* Isolation: a fresh copy of the baseline repository in
  `trial-app`, with no hidden tests, hidden benchmarks, verifier, or
  reference overlay.  The prompt forbade reading outside that directory.
* Outcome: the run completed.  It produced a computed-goto interpreter,
  loaded-form fused opcodes, a post-resolution peephole pass, a growable
  contiguous locals stack, four added semantic tests, and `NOTES.md`.

## Verifier result

Command (local verifier, same hidden suite as the Harbor verifier):

```
python3 task/tests/verify.py --app .../trial-app \
  --baseline .../task/environment/repo --tests .../task/tests \
  --log verifier-log
```

Result: **reward=1, score=100.00, geomean=2.2790**.

* 37 hidden programs × normal/GC-stress (74 runs): no mismatches.
* 60 randomized differential programs: no mismatches.
* 16 public tests and 4 added tests: all pass in normal and GC-stress modes.
* 9 hidden performance programs: all outputs match; geometric mean 2.2790x.
* Code quality 10/10, test quality 10/10, modification scope 8/8, code style
  7/7.

The raw rubric is in `verifier_rubric.json`; the source/tests/NOTES patch is
`patch.diff`; the four tests are in `tests-added/` and the model's notes are in
`NOTES.md`.

The model's own public-benchmark measurements (before the hidden suite) are in
`final_answer.md`; they are separate from the trusted hidden-suite result
above.

Package-level note: the trial snapshot of the baseline still contained a few
unused internal fused-opcode declarations and locals-pool fields.  Those were
removed from the final shipped baseline to avoid hinting at a solution; the
model's own tree is self-contained, and it was graded after the cleanup (the
recorded 2.2790x result).  The public benchmark files were also renamed
`pub_*` in the final package; the model code was unaffected.
