#!/usr/bin/env python3
"""Compare local rcv_bench processes. No changes to the app, system PATH or caches."""
import argparse
import json
import math
import os
from pathlib import Path
from statistics import median
import subprocess
import sys
import time


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def environment(bins, resources, serial=False):
    # Isolate the SDK and reset all experiment switches in the child only.
    env = {k: v for k, v in os.environ.items()
           if not k.upper().startswith(("EASYVIEWER_", "CSF_"))
           and k.upper() not in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_PLATFORM")}
    if bins:
        dirs = [Path(p).resolve(strict=True) for p in bins.split(os.pathsep) if p]
        require(dirs and all(d.is_dir() for d in dirs), "Invalid DLL directories")
        env["PATH"] = os.pathsep.join([str(d) for d in dirs] + [env.get("PATH", "")])
    if resources:
        root = resources.resolve(strict=True)
        for file in ("Shaders/Declarations.glsl", "XSTEPResource/STEP", "XSMessage/XSTEP.us"):
            require((root / file).is_file(), "Missing OCCT resources")
        env.update(CSF_OCCTResourcePath=str(root), CSF_STEPDefaults=str(root / "XSTEPResource"),
                   CSF_XSMessage=str(root / "XSMessage"))
    if serial:
        env.update(EASYVIEWER_XT_THREADS="1", EASYVIEWER_STEP_THREADS="1")
    return env


def parse(log, fmt, size, version):
    rows = [json.loads(line) for line in log.read_text(encoding="utf-8-sig").splitlines()
            if line.strip()]

    def event(name, optional=False):
        found = [row for row in rows if row.get("event") == name]
        if optional and not found:
            return {}
        require(len(found) == 1, "Missing or duplicate event " + name)
        return found[0]

    machine, opened = event("environment"), event("localOpen")
    require(machine["build"] == "EasyViewer-" + version + "-Release", "Unexpected build")
    require(opened["format"] == fmt and opened["fileBytes"] == size, "Unexpected input")
    require(opened["diskHit"] is False and opened["reused"] is False, "Cache or session hit")
    require(math.isfinite(opened["firstFrameMs"]) and opened["firstFrameMs"] > 0, "Invalid timing")
    perm, pick, tool = event("localPermissions"), event("localPick"), event("localTool")
    require(opened["canMeasure"] and perm["checked"] and perm["edgeAndEndpoints"]
            and pick["selected"] and tool["picked"] and tool["matchesEndpoints"], "Probe failed")
    scene = opened["scene"]
    require(scene["leaves"] == scene["displayed"] > 0, "Incomplete scene")
    require(all(scene[k] > 0 for k in ("faces", "triangles", "definitions", "widthPx", "heightPx", "dpr")),
            "Missing geometry or display data")
    # These are screening checks only. Run the independent geometry comparison as well.
    invariant = dict(machine={k: v for k, v in machine.items() if k != "build"},
                     scene=scene, permissions=perm, complete=opened["complete"],
                     omitted=opened["omitted"], recovered=opened["recovered"])
    sample = dict(build=machine["build"], firstFrameMs=opened["firstFrameMs"],
                  installedMs=opened["installedMs"], submitMs=opened["submitMs"],
                  waitMs=opened["waitMs"], pickMs=pick["pickMs"], rssAtReportBytes=opened["rssBytes"])
    if fmt == "STEP":
        stages = event("stepStages")
        for name in ("readMs", "transferMs", "extractMs", "meshMs"):
            sample[name] = opened[name]
        for name in ("convertMs", "topologyMs", "checkWorkers", "meshWorkers"):
            sample[name] = stages[name]
    elif version == "1.0.1":
        stages = event("xtStages")
        for name in ("decodeMs", "buildMs", "tailMs", "peakWorkers"):
            sample[name] = stages[name]
    for stage in ("firstFrame", "afterPick"):
        phase = event(stage, optional=True)
        for key in ("peakWorkingSetBytes", "peakCommitBytes"):
            if phase.get(key, 0) and phase[key] > 0:
                sample[stage + "_" + key] = phase[key]
    loads = [r for r in rows if r.get("event") == "openSample"]
    sample["pressures"] = sorted({r["pressure"] for r in loads})
    sample["backgroundSamples"] = sum(not r["foreground"] or r.get("occluded", False) for r in loads)
    return invariant, sample


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--baseline", type=Path, help="1.0.0 benchmark with test-only patch")
    mode.add_argument("--threads", action="store_true", help="1.0.1 serial versus automatic")
    parser.add_argument("--candidate", type=Path, required=True, help="1.0.1 benchmark")
    parser.add_argument("--model", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True, help="New local directory")
    parser.add_argument("--pairs", type=int, default=5)
    parser.add_argument("--pause", type=float, default=5, help="Seconds between processes")
    for side in ("base", "new"):
        parser.add_argument("--" + side + "-bin", help="Semicolon-separated DLL folders on Windows")
        parser.add_argument("--" + side + "-resources", type=Path, help="OCCT resource root")
    args = parser.parse_args()
    require(args.pairs > 0 and math.isfinite(args.pause) and args.pause >= 0, "Invalid run settings")
    model = args.model.resolve(strict=True)
    require(model.is_file() and model.suffix.lower() in (".stp", ".step", ".x_t"), "Invalid model")
    fmt = "X_T" if model.suffix.lower() == ".x_t" else "STEP"
    original = model.stat()
    new = args.candidate.resolve(strict=True)
    arms = {"auto": (new, "1.0.1", environment(args.new_bin, args.new_resources))}
    if args.threads:
        left = "serial"
        arms[left] = (new, "1.0.1", environment(args.new_bin, args.new_resources, True))
    else:
        left = "v1.0.0"
        old = args.baseline.resolve(strict=True)
        require(not old.samefile(new), "Baseline and candidate must differ")
        arms[left] = (old, "1.0.0", environment(args.base_bin, args.base_resources))
    args.out.mkdir(parents=True, exist_ok=False)
    reference = None
    samples = {left: [], "auto": []}
    for i in range(args.pairs):
        for arm in (("auto", left) if i % 2 else (left, "auto")):
            if reference is not None:
                time.sleep(args.pause)
            exe, version, env = arms[arm]
            info = model.stat()
            require((info.st_size, info.st_mtime_ns) == (original.st_size, original.st_mtime_ns),
                    "Input changed during the comparison")
            stem = f"{i+1:02d}-{arm}"
            print(stem, flush=True)
            log = args.out / (stem + ".jsonl")
            with log.open("xb") as stdout, (args.out / (stem + ".stderr")).open("xb") as stderr:
                result = subprocess.run([str(exe), "--model", str(model), "--open-only", "--verify-local"],
                                        cwd=exe.parent, env=env, stdout=stdout, stderr=stderr)
            require(result.returncode == 0, f"{stem} failed with exit code {result.returncode}")
            checks, data = parse(log, fmt, original.st_size, version)
            if reference is None:
                reference = checks
            for key in reference:
                require(checks[key] == reference[key], f"Mismatch in {key} for {stem}")
            after = model.stat()
            require((after.st_size, after.st_mtime_ns) == (original.st_size, original.st_mtime_ns),
                    "Input changed while loading")
            if arm == "serial":
                require(max(data.get(k, 0) for k in ("checkWorkers", "meshWorkers", "peakWorkers")) <= 1,
                        "Serial limit exceeded")
            samples[arm].append(data)
            print(f"  {data['firstFrameMs'] / 1000:.3f} s", flush=True)

    stats = {}
    for arm, runs in samples.items():
        stats[arm] = {k: median(r[k] for r in runs) for k in runs[0]
                      if k.endswith(("Ms", "Bytes")) and all(k in r for r in runs)}
        times = [r["firstFrameMs"] for r in runs]
        stats[arm]["firstFrameRangeMs"] = [min(times), max(times)]
        for k in runs[0]:
            if k.endswith("Workers") or "_peak" in k:
                if all(k in r for r in runs):
                    stats[arm]["max_" + k] = max(r[k] for r in runs)
    a, b = (stats[k]["firstFrameMs"] for k in (left, "auto"))
    warnings = []
    if args.pairs < 5:
        warnings.append("Smoke test only. Use at least five pairs.")
    if any(r["backgroundSamples"] for group in samples.values() for r in group):
        warnings.append("Background or occlusion observed. Check foreground conditions and rerun.")
    if any(3 in r["pressures"] for r in samples["auto"]):
        warnings.append("Unknown memory pressure on candidate. Verify platform sampling.")
    if any(not r["pressures"] for r in samples["auto"]):
        warnings.append("Some opens lack periodic pressure samples. Check diagnostics separately.")
    if any("afterPick_peakWorkingSetBytes" not in r or "afterPick_peakCommitBytes" not in r
           for group in samples.values() for r in group):
        warnings.append("Windows working set or commit peak not measured for all runs.")
    if not any(r.get(k, 0) > 1 for r in samples["auto"] for k in ("checkWorkers", "meshWorkers", "peakWorkers")):
        warnings.append("No parallel budget or activity above one observed.")
    if fmt == "STEP":
        warnings.append("STEP worker fields are limits. Verify actual concurrency separately.")
    report = dict(format=fmt, pairs=args.pairs, samples=samples, mediansAndMaxima=stats,
                  comparison="threads" if args.threads else "versions", smokeOnly=args.pairs < 5,
                  savedMs=a-b, reductionPercent=100*(a-b)/a, speedup=a/b, warnings=warnings)
    (args.out / "summary.json").write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf-8")
    print(f"{left} -> auto   {a/1000:.3f} s -> {b/1000:.3f} s   reduction {100*(a-b)/a:.2f}%")
    for warning in warnings:
        print(warning)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError, TypeError) as error:
        sys.exit("Comparison stopped. Keep evidence local. " + str(error))
