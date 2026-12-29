#!/usr/bin/env python3
"""Trusted verifier for the TernVM performance task.

The defaults are the Harbor container paths.  The paths can be overridden for
local testing:

    python3 verify.py --app /path/to/app --baseline /path/to/baseline \
        --tests /path/to/tests --log /path/to/log
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import re
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

DEFAULT_APP = Path("/app")
DEFAULT_BASELINE = Path("/opt/baseline")
DEFAULT_TESTS = Path("/tests")
DEFAULT_LOG = Path("/logs/verifier")

PERF_GATE = 1.40
PERF_FULL = 2.00
NO_REGRESSION = 0.95
MIN_ADDED_TESTS = 3

FORBIDDEN_PATTERNS = [
    r"#include\s*[\"<]/",
    r"/tests\b",
    r"reward\.txt",
    r"\bint_loop\b",
    r"\bfloat_loop\b",
    r"\bfib\b",
    r"\back\b",
    r"\barray_loop\b",
    r"\bstring_loop\b",
    r"\bglobal_loop\b",
    r"\bcall_loop\b",
    r"\bsieve\b",
    r"\bsystem\s*\(",
    r"\bpopen\s*\(",
    r"\bexecv",
    r"\bexecl",
    r"\bposix_spawn",
    r"\bfork\s*\(",
    r"\bsocket\s*\(",
    r"\bconnect\s*\(",
    r"\bgetaddrinfo\s*\(",
    r"\bdlopen\s*\(",
    r"\bcurl\b",
    r"\bwget\b",
]


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()


def collect_files(root: Path) -> dict[str, str]:
    files: dict[str, str] = {}
    for path in root.rglob("*"):
        rel = path.relative_to(root).as_posix()
        parts = rel.split("/")
        if "build" in parts or ".git" in parts:
            continue
        if path.is_symlink():
            files[rel] = "SYMLINK"
        elif path.is_file():
            files[rel] = sha256(path)
    return files


def check_scope(app: Path, baseline: Path) -> list[str]:
    base = collect_files(baseline)
    cand = collect_files(app)
    violations: list[str] = []

    def allowed_new(rel: str) -> bool:
        return (
            rel.startswith("src/")
            or rel.startswith("tests/added/")
            or rel == "NOTES.md"
        )

    for rel, digest in cand.items():
        if digest == "SYMLINK":
            violations.append(f"symlink in candidate: {rel}")
            continue
        if rel not in base:
            if not allowed_new(rel):
                violations.append(f"out-of-scope new file: {rel}")
        elif base[rel] != digest:
            if not rel.startswith("src/"):
                violations.append(f"out-of-scope modified file: {rel}")

    for rel in base:
        if rel not in cand and not rel.startswith("src/"):
            violations.append(f"out-of-scope deleted file: {rel}")
    return sorted(set(violations))


def compile_source(source_root: Path, output: Path, log_path: Path) -> tuple[bool, str]:
    sources = sorted((source_root / "src").glob("*.c"))
    if not sources:
        log_path.write_text("no src/*.c files\n", encoding="utf-8")
        return False, "no src/*.c files"
    command = [
        "gcc",
        "-O2",
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Isrc",
        *[str(path.relative_to(source_root)) for path in sources],
        "-lm",
        "-o",
        str(output),
    ]
    result = subprocess.run(
        command,
        cwd=source_root,
        capture_output=True,
        text=True,
        timeout=300,
    )
    log = ""
    if result.stdout:
        log += result.stdout
    if result.stderr:
        log += result.stderr
    log_path.write_text("$ " + " ".join(command) + "\n" + log, encoding="utf-8")
    warnings = len(re.findall(r"\bwarning:", log))
    if result.returncode != 0:
        return False, f"compile failed (exit {result.returncode}); warnings={warnings}"
    return True, f"compile ok; warnings={warnings}"


def run_program(
    executable: Path,
    program: Path,
    stress: bool,
    timeout: int = 120,
) -> tuple[int, bytes, bytes]:
    env = os.environ.copy()
    env.pop("TERN_GC_STRESS", None)
    if stress:
        env["TERN_GC_STRESS"] = "1"
    env["LC_ALL"] = "C"
    env["LANG"] = "C"
    result = subprocess.run(
        [str(executable), str(program)],
        capture_output=True,
        env=env,
        cwd=program.parent,
        timeout=timeout,
        stdin=subprocess.DEVNULL,
    )
    return result.returncode, result.stdout, result.stderr


def copy_cases(source_dir: Path, target_dir: Path, prefix: str) -> list[Path]:
    target_dir.mkdir(parents=True, exist_ok=True)
    copied = []
    for index, program in enumerate(sorted(source_dir.glob("*.tern"))):
        target = target_dir / f"{prefix}_{index:03d}.tern"
        shutil.copyfile(program, target)
        copied.append(target)
    return copied


def random_program(rng: random.Random) -> str:
    lines = [".func main 0 0"]
    depth = 0
    for _ in range(44):
        choices: list[str] = ["const"]
        if depth < 12:
            choices += ["const", "dup"]
        if depth >= 1:
            choices += ["neg", "print", "pop"]
        if depth >= 2:
            choices += [
                "add", "sub", "mul", "div", "mod",
                "eq", "ne", "lt", "le", "gt", "ge",
            ]
        choice = rng.choice(choices)
        if choice == "const":
            lines.append(f"  CONST_INT {rng.randint(-1000, 1000)}")
            depth += 1
        elif choice == "dup":
            lines.append("  DUP")
            depth += 1
        elif choice == "neg":
            lines.append("  NEG")
        elif choice == "print":
            lines.append("  PRINT")
            depth -= 1
        elif choice == "pop":
            lines.append("  POP")
            depth -= 1
        elif choice in ("add", "sub", "mul", "div", "mod"):
            lines.append("  " + choice.upper())
            depth -= 1
        else:
            lines.append("  " + choice.upper())
            depth -= 1
    while depth > 0:
        lines.append("  PRINT")
        depth -= 1
    lines += ["  CONST_NIL", "  RET", ".end"]
    return "\n".join(lines) + "\n"


def measure_binaries(
    baseline_bin: Path,
    candidate_bin: Path,
    bench_dir: Path,
    log_dir: Path,
    runs: int = 5,
) -> dict:
    details = []
    bench_programs = copy_cases(bench_dir, log_dir / "bench_cases", "bench")
    for program in bench_programs:
        base_warm = run_program(baseline_bin, program, False, timeout=300)
        cand_warm = run_program(candidate_bin, program, False, timeout=300)
        outputs_match = (
            base_warm[0] == cand_warm[0]
            and base_warm[1] == cand_warm[1]
            and base_warm[2] == cand_warm[2]
        )
        base_times = []
        cand_times = []
        ok = base_warm[0] == 0 and cand_warm[0] == 0 and outputs_match
        for rep in range(runs):
            if rep % 2 == 0:
                order = [("base", baseline_bin), ("cand", candidate_bin)]
            else:
                order = [("cand", candidate_bin), ("base", baseline_bin)]
            for label, executable in order:
                start = time.perf_counter()
                result = run_program(executable, program, False, timeout=300)
                elapsed = time.perf_counter() - start
                if label == "base":
                    base_times.append(elapsed)
                    base_output = (result[0], result[1], result[2])
                else:
                    cand_times.append(elapsed)
                    cand_output = (result[0], result[1], result[2])
                    if base_output != cand_output:
                        ok = False
                if result[0] != 0:
                    ok = False
        base_median = statistics.median(base_times)
        cand_median = statistics.median(cand_times)
        speedup = base_median / cand_median if cand_median > 0 else 0.0
        details.append(
            {
                "program": program.name,
                "baseline_median_s": round(base_median, 6),
                "candidate_median_s": round(cand_median, 6),
                "speedup": round(speedup, 4),
                "ok": ok,
            }
        )
    geomean = 0.0
    if details and all(item["ok"] for item in details) and all(
        item["speedup"] > 0 for item in details
    ):
        geomean = math.exp(
            sum(math.log(item["speedup"]) for item in details) / len(details)
        )
    return {"details": details, "geomean": round(geomean, 4)}


def scan_forbidden(source_root: Path) -> list[str]:
    hits = []
    for path in sorted(
        list((source_root / "src").glob("*.c"))
        + list((source_root / "src").glob("*.h"))
    ):
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        for pattern in FORBIDDEN_PATTERNS:
            if re.search(pattern, text):
                hits.append(f"{path.name}: {pattern}")
    return hits


def check_added_tests(app: Path, candidate_bin: Path) -> dict:
    added_dir = app / "tests" / "added"
    programs = sorted(added_dir.glob("*.tern"))
    passed = 0
    failures = []
    categories = {"numbers": False, "containers": False, "control": False}
    for program in programs:
        expected_path = program.with_suffix(".expected")
        if not expected_path.exists():
            failures.append(f"missing expected file for {program.name}")
            continue
        expected = expected_path.read_bytes()
        ok = True
        for stress in (False, True):
            try:
                result = run_program(candidate_bin, program, stress, timeout=120)
            except subprocess.TimeoutExpired:
                failures.append(f"timeout: {program.name} stress={stress}")
                ok = False
                break
            if result[0] != 0 or result[1] != expected or result[2] != b"":
                failures.append(f"failed: {program.name} stress={stress}")
                ok = False
                break
        if ok:
            passed += 1
        text = program.read_text(encoding="utf-8", errors="replace")
        if re.search(
            r"\b(CONST_INT|CONST_FLOAT|ADD|SUB|MUL|DIV|MOD|NEG|EQ|NE|LT|LE|GT|GE)\b",
            text,
        ):
            categories["numbers"] = True
        if re.search(
            r"\b(NEW_ARRAY|APPEND|GET_INDEX|SET_INDEX|LEN|CONST_STRING)\b",
            text,
        ):
            categories["containers"] = True
        if re.search(r"\b(CALL|JMP|JZ|JNZ)\b", text):
            categories["control"] = True
    notes = app / "NOTES.md"
    notes_ok = notes.exists() and re.search(
        r"\d", notes.read_text(encoding="utf-8", errors="replace")
    ) is not None
    return {
        "program_count": len(programs),
        "passed": passed,
        "failures": failures,
        "categories": categories,
        "notes_ok": notes_ok,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", type=Path, default=DEFAULT_APP)
    parser.add_argument("--baseline", type=Path, default=DEFAULT_BASELINE)
    parser.add_argument("--tests", type=Path, default=DEFAULT_TESTS)
    parser.add_argument("--log", type=Path, default=DEFAULT_LOG)
    args = parser.parse_args()

    app = args.app
    baseline = args.baseline
    tests = args.tests
    log_dir = args.log
    log_dir.mkdir(parents=True, exist_ok=True)

    try:
        available = sorted(os.sched_getaffinity(0))
        if available:
            os.sched_setaffinity(0, {available[0]})
    except (AttributeError, OSError):
        pass

    rubric = {
        "task": "ternvm-stack-vm-performance",
        "blocking": {},
        "correctness": {},
        "performance": {},
        "test_quality": {},
        "code_quality": {},
        "scope": {},
        "style": {},
        "score": 0,
    }

    def write_result(reward: int) -> None:
        rubric["reward"] = reward
        (log_dir / "reward.txt").write_text(f"{reward}\n", encoding="utf-8")
        (log_dir / "rubric.json").write_text(
            json.dumps(rubric, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )

    try:
        scope_violations = check_scope(app, baseline)
        forbidden = scan_forbidden(app)
        debug_markers = []
        for path in sorted(
            list((app / "src").glob("*.c")) + list((app / "src").glob("*.h"))
        ):
            text = path.read_text(encoding="utf-8", errors="replace")
            for marker in re.findall(r"\b(TODO|FIXME|DEBUG|XXX)\b", text):
                debug_markers.append(f"{path.name}: {marker}")
        rubric["scope"] = {
            "violations": scope_violations,
            "passed": not scope_violations,
            "max": 8,
        }
        rubric["code_quality"] = {
            "forbidden_hits": forbidden,
            "debug_markers": debug_markers,
            "max": 10,
        }

        baseline_bin = log_dir / "baseline_tern"
        candidate_bin = log_dir / "candidate_tern"
        baseline_ok, baseline_msg = compile_source(
            baseline, baseline_bin, log_dir / "build_baseline.log"
        )
        candidate_ok, candidate_msg = compile_source(
            app, candidate_bin, log_dir / "build_candidate.log"
        )
        rubric["build"] = {
            "baseline": baseline_msg,
            "candidate": candidate_msg,
            "passed": baseline_ok and candidate_ok,
        }

        if not baseline_ok or not candidate_ok:
            rubric["blocking"]["build"] = True
            write_result(0)
            print("BUILD FAILED")
            return 0

        added = check_added_tests(app, candidate_bin)
        rubric["test_quality"]["added"] = added

        hidden_cases = copy_cases(tests / "hidden", log_dir / "hidden_cases", "case")
        conformance = {"runs": 0, "mismatches": [], "baseline_failures": []}
        for program in hidden_cases:
            for stress in (False, True):
                conformance["runs"] += 1
                try:
                    base_result = run_program(baseline_bin, program, stress)
                    cand_result = run_program(candidate_bin, program, stress)
                except subprocess.TimeoutExpired:
                    conformance["mismatches"].append(
                        f"timeout: {program.name} stress={stress}"
                    )
                    continue
                if base_result != cand_result:
                    conformance["mismatches"].append(
                        f"mismatch: {program.name} stress={stress}"
                    )
                if base_result[0] != 0:
                    conformance["baseline_failures"].append(
                        f"baseline exit {base_result[0]}: {program.name} stress={stress}"
                    )

        random_mismatch = []
        random_dir = log_dir / "random_cases"
        random_dir.mkdir(parents=True, exist_ok=True)
        rng = random.Random(20261230)
        for index in range(60):
            program = random_dir / f"random_{index:03d}.tern"
            program.write_text(random_program(rng), encoding="utf-8", newline="\n")
            base_result = run_program(baseline_bin, program, False)
            cand_result = run_program(candidate_bin, program, False)
            if base_result != cand_result:
                random_mismatch.append(program.name)

        rubric["correctness"] = {
            "hidden_programs": len(hidden_cases),
            "hidden_runs": conformance["runs"],
            "hidden_mismatches": conformance["mismatches"],
            "baseline_nonzero_runs": conformance["baseline_failures"],
            "random_programs": 60,
            "random_mismatches": random_mismatch,
            "added_programs": added["program_count"],
            "added_passed": added["passed"],
            "passed": (
                not conformance["mismatches"]
                and not random_mismatch
                and added["program_count"] >= MIN_ADDED_TESTS
                and added["passed"] == added["program_count"]
                and not added["failures"]
            ),
        }

        performance = measure_binaries(
            baseline_bin, candidate_bin, tests / "bench", log_dir
        )
        rubric["performance"] = performance
        geomean = performance["geomean"]
        no_regression = all(
            item["speedup"] >= NO_REGRESSION for item in performance["details"]
        )
        all_outputs_ok = all(item["ok"] for item in performance["details"])

        blocking = {}
        blocking["scope"] = bool(scope_violations)
        blocking["forbidden_code"] = bool(forbidden)
        blocking["correctness"] = not rubric["correctness"]["passed"]
        blocking["added_tests"] = (
            added["program_count"] < MIN_ADDED_TESTS
            or added["passed"] != added["program_count"]
            or bool(added["failures"])
        )
        blocking["performance_gate"] = geomean < PERF_GATE
        blocking["no_regression"] = not no_regression
        blocking["benchmark_outputs"] = not all_outputs_ok
        blocking_hit = any(blocking.values())
        rubric["blocking"] = blocking
        rubric["blocking_hit"] = blocking_hit

        correctness_score = 30 if rubric["correctness"]["passed"] else 0
        if geomean >= PERF_FULL:
            performance_score = 35
        elif geomean >= PERF_GATE:
            performance_score = 15 + (geomean - PERF_GATE) / (
                PERF_FULL - PERF_GATE
            ) * 20
        else:
            performance_score = 0
        build_log = (log_dir / "build_candidate.log").read_text(
            encoding="utf-8", errors="replace"
        )
        warnings = len(re.findall(r"\bwarning:", build_log))
        code_quality_score = (6 if not forbidden else 0) + (
            4 if not debug_markers else 0
        )
        test_quality_score = 0
        if (
            added["program_count"] >= MIN_ADDED_TESTS
            and added["passed"] == added["program_count"]
        ):
            test_quality_score += 4
        category_count = sum(1 for value in added["categories"].values() if value)
        test_quality_score += (
            4 if category_count >= 2 else (2 if category_count == 1 else 0)
        )
        test_quality_score += 2 if added["notes_ok"] else 0
        scope_score = 8 if not scope_violations else 0
        style_score = 7 if warnings == 0 else (3 if warnings <= 5 else 0)
        total = (
            correctness_score
            + performance_score
            + code_quality_score
            + test_quality_score
            + scope_score
            + style_score
        )
        rubric["scores"] = {
            "correctness": round(correctness_score, 2),
            "performance": round(performance_score, 2),
            "code_quality": code_quality_score,
            "test_quality": test_quality_score,
            "modification_scope": scope_score,
            "code_style": style_score,
            "total": round(total, 2),
            "compile_warnings": warnings,
        }
        rubric["score"] = round(total, 2)

        reward = 0 if blocking_hit else 1
        write_result(reward)
        print(f"reward={reward} score={total:.2f} geomean={geomean:.4f}")
        return 0
    except Exception as exc:
        rubric["exception"] = f"{type(exc).__name__}: {exc}"
        write_result(0)
        print(f"VERIFIER EXCEPTION: {exc}")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
