# Sources, licenses, and authorization

## 1. Original material

Everything in this task package that originates with the authors was written
for this order.  No code, data, benchmark, test, or prose was copied from the
customer, from another order, or from a third party.

| Material | Origin | License |
| --- | --- | --- |
| TernVM baseline (`environment/repo/src/**`) | Original C11 implementation written for this order | MIT |
| TernVM reference overlay (`solution/src/**`, `solution/tests/**`) | Original modifications and tests written for this order | MIT |
| Public tests and public benchmarks | Original programs written for this order | MIT |
| Hidden tests, hidden benchmarks, verifier, and randomized generator | Original programs and code written for this order | MIT |
| `instruction.md`, `README.md`, `docs/isa.md`, `RUBRIC.md`, `BLOCKING_CRITERIA.md`, this file | Original prose written for this order | MIT |

The baseline repository carries the MIT license text in its `LICENSE` file.
The task package carries the same license at its root.  The MIT license
permits copying, modification, redistribution, sublicensing, and use without
a field-of-use restriction; it therefore covers use for AI model training,
fine-tuning, evaluation, and further modification and distribution.  No
separate permission from a third-party author is needed because no
third-party material is included.

## 2. Toolchain and infrastructure

The agent image is built from `gcc:13-bookworm` (digest
`sha256:8b415224ed9c921155ad877fe7439d5437c0679915e383cc25c7d3ccc7590866`).
It contains GCC, GNU make, Debian userland, and Python 3.  These are used as a
toolchain only; they are not presented as original work and their own
licenses (GPL, Debian copyright notices, PSF license, etc.) remain in force.
The task package does not redistribute the image; it references the public
image by digest.  Harbor and Docker are used only to build and run the task.
The image build performs no `apt-get` and needs no network.

No third-party library is linked into TernVM; the C sources use only the C
standard library and `-lm`.

## 3. No restricted content

* No real production data, customer data, credentials, API keys, private
  logs, or personal information is included.
* All test programs are synthetic and deterministic.  They print numbers,
  booleans, and short synthetic strings only.
* The hidden tests and hidden benchmarks are original synthetic programs.
* The reference solution is original code; no upstream repository history or
  patch is shipped.
* The model-trial record contains only the prompt, the model's own output or
  patch, test commands, and aggregated timings.  It contains no customer data
  and no hidden test contents beyond what the verifier logs for scoring.

## 4. Model trial

The trial record under `trials/attempt1/` states the actual serving route and
runtime model identifier available to the authors (the DeepSeek Harness agent
route; runtime identifier `deepseek-v4.1-flash-agent`), the date, the prompt
given to the model, its final response, the source patch, the four added
tests, its `NOTES.md`, the verifier command and result, and the rubric score.
It is a real model output, not a placeholder.  The run completed and the
trusted verifier graded it **reward=1, score=100.00, geometric mean 2.2790x**
(37 hidden programs in normal and GC-stress modes, 60 randomized programs,
16 public tests, and 4 added tests all passed).  Model weights are not
included.  No customer data, private credential, or hidden test content is
included in the trial record.

## 5. Publication and delivery

The complete package, including the hidden tests, hidden benchmarks, reference
solution, and model-trial records, is published in the public repository
<https://github.com/laisy25/clawhunt-23244-ternvm>.  This repository is the
delivery channel: the buyer can clone it without an account or a platform
attachment.  All material in the repository is original to the authors, is
released under the MIT license, and contains no customer data, credentials,
personal information, or third-party content.  The client's stated rights
cover use for AI model training, fine-tuning, evaluation, and modification;
no client data is present.  The repository deliberately includes the hidden
tests, reference overlay, and trial records so that the buyer can audit the
complete deliverable; internal pricing, submission, and control files are not
included.  No unpublished archive or split-volume delivery is required.
