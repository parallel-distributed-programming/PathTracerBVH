#!/usr/bin/env python3
"""Measure original serial, revised serial and OpenMP BVH construction.

Only a full BVH::build call is timed, on a fresh BVH and immutable triangles.
Compiles the same driver with identical optimization/OpenMP flags against both
revisions. Configurations run in a reproducibly shuffled order; each gets an
untimed warmup and repeated samples in its own process. No renderer is timed.
"""

import argparse
import csv
from datetime import datetime, timezone
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import random
import shlex
import statistics
import subprocess


RAW_FIELDS = ["config_order", "variant", "detail", "triangles", "threads",
              "actual_threads", "cutoff", "repetition", "build_seconds", "nodes", "depth"]
SUMMARY_FIELDS = ["variant", "detail", "triangles", "threads", "actual_threads", "cutoff",
                  "repeats", "median_seconds", "min_seconds", "max_seconds", "mean_seconds",
                  "stdev_seconds", "nodes", "depth", "speedup_vs_original",
                  "speedup_vs_new_serial", "scaling_vs_omp1"]


def capture(command, **kwargs):
    return subprocess.run(command, check=True, text=True, capture_output=True, **kwargs).stdout.strip()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def integers(value):
    try:
        result = [int(item) for item in value.split(",")]
    except ValueError as error:
        raise argparse.ArgumentTypeError("expected comma-separated integers") from error
    if not result or len(set(result)) != len(result):
        raise argparse.ArgumentTypeError("values must be nonempty and unique")
    return result


def export_sources(repo, revision, destination):
    commit = capture(["git", "rev-parse", revision + "^{commit}"], cwd=repo)
    paths = capture(["git", "ls-tree", "-r", "--name-only", commit, "--", "src"], cwd=repo).splitlines()
    for name in paths:
        path = Path(name)
        if path.suffix not in (".cc", ".h"):
            continue
        if path.is_absolute() or ".." in path.parts or path.parts[0] != "src":
            raise RuntimeError("Unexpected source path in reference revision")
        target = destination / path
        target.parent.mkdir(parents=True, exist_ok=True)
        data = subprocess.run(["git", "show", commit + ":" + name], cwd=repo,
                              check=True, capture_output=True).stdout
        target.write_bytes(data)
    return commit


def source_hashes(root):
    files = [root / "src" / name for name in ("bvh.cc", "geometry.cc", "scene.cc")]
    files += sorted((root / "src/include").glob("*.h"))
    return {str(path.relative_to(root)): digest(path) for path in files}


def summarize(rows, destination):
    groups = {}
    for row in rows:
        key = (row["variant"], int(row["detail"]), int(row["threads"]), int(row["cutoff"]))
        groups.setdefault(key, []).append(row)
    summaries = []
    for key, group in sorted(groups.items()):
        invariants = {(r["triangles"], r["actual_threads"], r["nodes"], r["depth"]) for r in group}
        if len(invariants) != 1:
            raise RuntimeError("Unexpected statistics change between repetitions")
        values = [float(row["build_seconds"]) for row in group]
        item = {field: group[0][field] for field in
                ("variant", "detail", "triangles", "threads", "actual_threads", "cutoff", "nodes", "depth")}
        item.update(repeats=len(values), median_seconds=statistics.median(values),
                    min_seconds=min(values), max_seconds=max(values), mean_seconds=statistics.mean(values),
                    stdev_seconds=statistics.stdev(values) if len(values) > 1 else 0.0)
        summaries.append(item)
    original = {int(s["detail"]): s["median_seconds"] for s in summaries if s["variant"] == "original_serial"}
    serial = {int(s["detail"]): s["median_seconds"] for s in summaries if s["variant"] == "new_serial"}
    omp1 = {(int(s["detail"]), int(s["cutoff"])): s["median_seconds"] for s in summaries
            if s["variant"] == "omp" and int(s["threads"]) == 1}
    with destination.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=SUMMARY_FIELDS)
        writer.writeheader()
        for item in summaries:
            detail, elapsed = int(item["detail"]), item["median_seconds"]
            if elapsed <= 0:
                raise RuntimeError("Timing resolution was insufficient for a sample")
            item["speedup_vs_original"] = original[detail] / elapsed
            item["speedup_vs_new_serial"] = serial[detail] / elapsed
            key = (detail, int(item["cutoff"]))
            item["scaling_vs_omp1"] = omp1[key] / elapsed if item["variant"] == "omp" and key in omp1 else ""
            writer.writerow(item)
    return summaries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--output-dir", type=Path, default=Path("benchmark-results"))
    parser.add_argument("--baseline-ref", default="af4049c")
    parser.add_argument("--details", type=integers, default=[3, 5, 6, 7])
    parser.add_argument("--threads", type=integers, default=[1, 2, 4, 8, 16])
    parser.add_argument("--cutoffs", type=integers, default=[512, 2048, 8192])
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--warmups", type=int, default=1)
    parser.add_argument("--seed", type=int, default=20261201)
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    if any(d < 0 or d > 8 for d in args.details) or min(args.threads + args.cutoffs) < 1:
        parser.error("details must be within 0..8; threads and cutoffs must be positive")
    if args.repeats < 1 or args.warmups < 0:
        parser.error("repeats >= 1 and warmups >= 0 required")
    repo, out = args.repo.resolve(), args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if any((out / name).exists() for name in ("raw.csv", "summary.csv", "metadata.json")):
        parser.error("output directory already contains results; choose a new directory")
    driver = Path(__file__).resolve().parent / "bvh_bench.cc"
    reference = out / "reference_source"
    baseline_commit = export_sources(repo, args.baseline_ref, reference)
    flags = ["-std=c++17", "-O3", "-Wall", "-Wextra", "-fopenmp"]
    commands = {}
    binaries = {}
    for variant, root in (("original", reference), ("modified", repo)):
        binary = out / ("bench_" + variant)
        command = [args.cxx, *flags]
        if variant == "original":
            command += ["-DBVH_BASELINE"]
        command += ["-I", str(root / "src/include"), str(driver)]
        command += [str(root / "src" / name) for name in ("bvh.cc", "geometry.cc", "scene.cc")]
        command += ["-o", str(binary)]
        commands[variant], binaries[variant] = command, binary

    environment = os.environ.copy()
    environment["OMP_DYNAMIC"] = "FALSE"
    environment.setdefault("OMP_PROC_BIND", "close")
    environment.setdefault("OMP_PLACES", "cores")
    configurations = []
    for detail in args.details:
        configurations += [("original_serial", detail, 1, 2048), ("new_serial", detail, 1, 2048)]
        configurations += [("omp", detail, threads, cutoff) for threads in args.threads for cutoff in args.cutoffs]
    random.Random(args.seed).shuffle(configurations)
    metadata = {
        "status": "started", "started_at_utc": datetime.now(timezone.utc).isoformat(),
        "repository": str(repo), "repository_commit": capture(["git", "rev-parse", "HEAD"], cwd=repo),
        "repository_status_before": capture(["git", "status", "--porcelain"], cwd=repo),
        "baseline_commit": baseline_commit, "compiler": capture([args.cxx, "--version"]),
        "compiler_flags": flags, "compile_commands": commands,
        "machine": platform.machine(), "platform": platform.platform(), "logical_cpus": os.cpu_count(),
        "cpu_affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
        "openmp_environment": {k: v for k, v in sorted(environment.items()) if k.startswith("OMP_") or k.startswith("GOMP_")},
        "source_sha256": source_hashes(repo), "baseline_source_sha256": source_hashes(reference),
        "driver_sha256": digest(driver), "runner_sha256": digest(Path(__file__).resolve()),
        "details": args.details, "threads": args.threads, "cutoffs": args.cutoffs,
        "repeats": args.repeats, "warmups": args.warmups, "shuffle_seed": args.seed,
        "configuration_order": configurations,
        "timing_scope": "Complete BVH::build call on a fresh object, including allocations, index/centroid initialization and internal temporary cleanup; excludes scene generation, statistics/output and final BVH destruction.",
        "input_reset": "Geometry remains immutable in original order; each build initializes its own tri_index. Allocator and cache state are warmed, not reset.",
        "actual_threads_scope": "For OpenMP inputs with triangle count > cutoff, an untimed runtime-team probe with dynamic adjustment disabled; matches the builder root-entry condition. Serial and small-cutoff-path builds report one.",
        "comparisons": "speedup_vs_original = original serial median / candidate median; speedup_vs_new_serial uses revised serial; scaling_vs_omp1 uses matching detail and cutoff.",
        "scope": "Measurements are for this recorded execution environment, not automatically the course machine.",
    }
    try:
        metadata["lscpu"] = capture(["lscpu"])
    except (OSError, subprocess.CalledProcessError):
        metadata["lscpu"] = "unavailable"
    metadata_path = out / "metadata.json"
    def save_metadata():
        metadata_path.write_text(json.dumps(metadata, indent=2) + "\n")
    save_metadata()
    rows = []
    try:
        for variant, command in commands.items():
            print("Compile:", shlex.join(command), flush=True)
            result = subprocess.run(command, text=True, capture_output=True)
            (out / (variant + "_compile.log")).write_text(result.stdout + result.stderr)
            result.check_returncode()
        with (out / "raw.csv").open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=RAW_FIELDS)
            writer.writeheader()
            for order, (variant, detail, threads, cutoff) in enumerate(configurations, 1):
                binary = binaries["original" if variant == "original_serial" else "modified"]
                command = [str(binary), "--detail", str(detail), "--mode", "omp" if variant == "omp" else "serial",
                           "--threads", str(threads), "--cutoff", str(cutoff),
                           "--repeats", str(args.repeats), "--warmups", str(args.warmups)]
                result = subprocess.run(command, check=True, text=True, capture_output=True, env=environment)
                samples = list(csv.DictReader(io.StringIO(result.stdout)))
                if len(samples) != args.repeats or any(row["variant"] != variant for row in samples):
                    raise RuntimeError("Unexpected sample count or variant from benchmark")
                expected_threads = threads if variant == "omp" and int(samples[0]["triangles"]) > cutoff else 1
                if any(int(row["actual_threads"]) != expected_threads for row in samples):
                    raise RuntimeError("OpenMP runtime team size differs from requested thread count")
                for row in samples:
                    row["config_order"] = order
                    writer.writerow(row)
                    rows.append(row)
                stream.flush()
                elapsed = statistics.median(float(row["build_seconds"]) for row in samples)
                print("[{}/{}] {} D={} threads={} cutoff={} median={:.3f} ms".format(
                    order, len(configurations), variant, detail, threads, cutoff, elapsed * 1000), flush=True)
                metadata["completed_configurations"] = order
                save_metadata()
        summaries = summarize(rows, out / "summary.csv")
        metadata["status"] = "completed"
        metadata["summary_rows"] = len(summaries)
        metadata["source_sha256_after"] = source_hashes(repo)
        if metadata["source_sha256_after"] != metadata["source_sha256"]:
            raise RuntimeError("Source files changed during benchmark; results must not be used")
        print("Saved:", out, flush=True)
    except BaseException as error:
        metadata["status"] = "failed"
        metadata["error"] = str(error)
        raise
    finally:
        metadata["finished_at_utc"] = datetime.now(timezone.utc).isoformat()
        metadata["repository_status_after"] = capture(["git", "status", "--porcelain"], cwd=repo)
        save_metadata()


if __name__ == "__main__":
    main()
