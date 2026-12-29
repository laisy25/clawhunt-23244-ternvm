# Model trial record

`attempt1/` is a real DeepSeek Harness subagent run with runtime model
identifier `deepseek-v4.1-flash-agent` (provider `my`, model `my`) on
2026-12-30.  It used a fresh baseline copy with no hidden tests, hidden
benchmarks, reference overlay, or verifier.  The run completed and produced a
computed-goto interpreter, fused opcodes, a growable locals stack, four
semantic tests, and `NOTES.md`.

Trusted verifier result on that tree: **reward=1, score=100.00, geometric
mean 2.2790x**.  The prompt, closing message, source patch, added tests,
notes, verifier rubric, and status are recorded.  The authoring reference
solution is separate and lives under `../solution/`.
