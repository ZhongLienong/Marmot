#!/usr/bin/env python3
"""
Run the benchmark suite and report per-benchmark medians.

Optionally compares two sides with interleaved runs, so machine drift affects
both equally: two compilers, each run with its matching marmotvm. To keep a
baseline, copy both projects' executables into one folder before changing sources.

Usage:
    python scripts/bench/bench.py                         # the Release build
    python scripts/bench/bench.py --runs 7                # more samples
    python scripts/bench/bench.py --compare old/out/marmotc
    python scripts/bench/bench.py --exe path/to/marmotc
    python scripts/bench/bench.py --every                 # every file in benchmarks/
"""

from __future__ import annotations

import argparse
import os
import re
from dataclasses import dataclass
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from lib.host import REPO_ROOT as ROOT
from lib.host import checkout_environment
from lib.presets import BuildTree, add_build_arguments
from lib.program import checkout_build_plan, vm_beside

WORKLOADS = [
    ROOT / "benchmarks" / "all" / "all.mmt",
    ROOT / "benchmarks" / "perf_sort_100k" / "perf_sort_100k.mmt",
    ROOT / "benchmarks" / "perf_text_midsize" / "perf_text_midsize.mmt",
    ROOT / "benchmarks" / "gc_churn" / "gc_churn.mmt",
]

RESULT_PATTERN = re.compile(r"^(.*?)(?: benchmark)? took (\d+(?:\.\d+)?) milliseconds", re.MULTILINE)
# The other files print "<what> (<details>): N ms" or "<what> in N ms".
MS_PATTERN = re.compile(r"^(.*?)(?::| in) (\d+(?:\.\d+)?) ms$", re.MULTILINE)


def every_workload() -> list[Path]:
    """The files in benchmarks/ that print a timing."""
    def prints_timing(path: Path) -> bool:
        source = path.read_text(encoding="utf-8")
        return "milliseconds" in source or '" ms"' in source
    return sorted(path for path in (ROOT / "benchmarks").glob("*/*.mmt") if prints_timing(path))


def run_workload(exe: Path, workload: Path, prefix: bool) -> dict[str, float]:
    # marmotc builds the workload; the matching marmotvm runs what is measured.
    environment = checkout_environment()
    environment["MARMOT_PATH"] = os.pathsep.join((environment["MARMOT_PATH"], str(ROOT / "benchmarks/support")))
    with tempfile.TemporaryDirectory(prefix="marmot-bench-") as directory:
        scratch = Path(directory)
        program = scratch / (workload.stem + ".mmc")
        plan = checkout_build_plan(scratch / "plan.json", ROOT, environment)
        built = subprocess.run(
            [str(exe), "build", str(workload), "-o", str(program), "--quiet", *plan],
            cwd=ROOT, env=environment, timeout=600, capture_output=True, text=True,
            encoding="utf-8", errors="replace",
        )
        if built.returncode != 0:
            sys.exit(f"{exe} failed to compile {workload.name} (exit={built.returncode})\n{built.stdout}{built.stderr}")
        library_path = environment.get("MARMOT_LIBRARY_PATH")
        if library_path:
            environment["MARMOT_LIBRARY_PATH"] = os.pathsep.join(
                str(ROOT / entry) for entry in library_path.split(os.pathsep) if entry
            )
        vm = vm_beside(exe)
        if vm.parent != Path("."):
            vm = ROOT / vm
        # Some workloads write files relative to the VM's working directory.
        proc = subprocess.run(
            [str(vm), "run", str(program)],
            capture_output=True,
            text=True,
            cwd=directory,
            env=environment,
            timeout=600,
        )
    if proc.returncode != 0:
        sys.exit(f"{workload.name}: benchmark failed (exit={proc.returncode})\n{proc.stdout}\n{proc.stderr}")
    results = {}
    for match in [*RESULT_PATTERN.finditer(proc.stdout), *MS_PATTERN.finditer(proc.stdout)]:
        label = re.sub(r"\x1b\[[0-9;]*m", "", match.group(1)).strip()
        label = label.split(":")[0].split(" (")[0].strip()
        # Several files time the same thing, so --every says whose it is.
        results[f"{workload.stem}: {label}" if prefix else label] = float(match.group(2))
    if not results:
        sys.exit(f"{workload.name}: no benchmark output (exit={proc.returncode})\n{proc.stdout}\n{proc.stderr}")
    return results


def collect(sides: list[Path], workloads: list[Path], runs: int) -> dict[Path, dict[str, list[float]]]:
    samples: dict[Path, dict[str, list[float]]] = {side: {} for side in sides}
    prefix = workloads != WORKLOADS
    for run_index in range(runs):
        for workload in workloads:
            for side in sides:  # interleave the sides within each workload
                for label, ms in run_workload(side, workload, prefix).items():
                    samples[side].setdefault(label, []).append(ms)
        print(f"  run {run_index + 1}/{runs} done", file=sys.stderr)
    return samples


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Run Marmot benchmarks and report medians.")
    add_build_arguments(parser, default="Release")
    parser.add_argument("--exe", type=Path, default=None, help="marmotc to benchmark, instead of the build's")
    parser.add_argument("--compare", type=Path, default=None, help="Baseline marmotc for A/B comparison")
    parser.add_argument("--every", action="store_true", help="Run every timed file in benchmarks/, not only the usual workloads")
    parser.add_argument("--runs", type=int, default=5, help="Samples per benchmark (default 5)")
    args = parser.parse_args(argv)

    current = args.exe.resolve() if args.exe else BuildTree.from_args(args).require_compiler()
    baseline = args.compare.resolve() if args.compare else None
    if baseline == current:
        parser.error("the baseline is the same compiler as the current side")
    sides = [current] if baseline is None else [baseline, current]

    samples = collect(sides, every_workload() if args.every else WORKLOADS, args.runs)

    labels: list[str] = []
    for per_exe in samples.values():
        for label in per_exe:
            if label not in labels:
                labels.append(label)

    name_width = max(len(label) for label in labels) + 2
    if baseline is not None:
        print(f"baseline: {baseline}\ncurrent:  {current}\n")
        print(f"{'benchmark':<{name_width}}{'baseline':>10}{'current':>10}{'delta':>9}")
        for label in labels:
            base = statistics.median(samples[baseline].get(label, [0]))
            curr = statistics.median(samples[current].get(label, [0]))
            delta = f"{(curr - base) / base * 100:+.1f}%" if base else "n/a"
            print(f"{label:<{name_width}}{base:>8.2f}ms{curr:>8.2f}ms{delta:>9}")
    else:
        print(f"{'benchmark':<{name_width}}{'median':>10}{'min':>10}{'max':>10}")
        for label in labels:
            values = samples[current][label]
            print(f"{label:<{name_width}}{statistics.median(values):>8.2f}ms{min(values):>8.2f}ms{max(values):>8.2f}ms")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
