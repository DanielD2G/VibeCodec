"""Real-time, one-frame-at-a-time VBC2 benchmark. Includes every cut and full reconstruction."""
import argparse
import csv
import hashlib
import json
import math
import statistics
import subprocess
import tempfile
from pathlib import Path

from bench import FPS, ROOT, generate, quality, quality_raw, summary
from live import sequence

BINARY = ROOT / "build/vbc2.exe"


def metrics(rows, key):
    t = sorted(float(r[key]) / 1000 for r in rows)
    return {"samples": len(t), "mean_ms": round(statistics.mean(t), 5),
            **{f"p{p}_ms": round(t[math.ceil(len(t) * p / 100) - 1], 5) for p in (50, 95, 99)},
            "max_ms": round(t[-1], 5), "sub_ms": sum(x < 1 for x in t),
            "sub_ms_percent": round(100 * sum(x < 1 for x in t) / len(t), 3),
            "over_period": sum(x > 1000 / FPS for x in t)}


def summarize(paths, seconds):
    rows, legs = [], []
    peaks = {"bytes": 0, "wire": 0}
    for path in paths:
        with path.open() as f:
            run = list(csv.DictReader(f))
        if len(run) != seconds * FPS:
            raise RuntimeError("Incomplete run")
        window = dict.fromkeys(peaks, 0)
        for i, r in enumerate(run):
            n = int(r["bytes"])
            shards = (n + 8 + 1383) // 1384
            wire = 1534 * (shards + max(2, (shards+4)//5) + (shards-1)//200)
            if int(r["frame"]) != i or int(r["kind"]) not in (3, 4, 5) or n <= 16:
                raise ValueError("Frame missing, repeated with HOLD or out of sequence")
            if int(r["wire"]) != wire:
                raise ValueError("Incorrect FEC model")
            for key in window:
                window[key] += int(r[key])
                if i >= FPS:
                    window[key] -= int(run[i - FPS][key])
                peaks[key] = max(peaks[key], window[key])
        legs.append(metrics(run, "total_us"))
        rows.extend(run)
    if peaks["bytes"] * 8 > 238988000 or peaks["wire"] * 8 > 298500000:
        raise ValueError("Budget exceeded")
    by_mode = {}
    for kind, name in [("3", "motion"), ("4", "palette"), ("5", "intra")]:
        subset = [r for r in rows if r["kind"] == kind]
        if subset:
            by_mode[name] = metrics(subset, "total_us")
    return {"encode": metrics(rows, "us"), "decode": metrics(rows, "dec_us"),
            "total": metrics(rows, "total_us"), "legs": legs, "modes": by_mode,
            "missed": sum(int(r["missed"]) for r in rows),
            "max_record_B": max(int(r["bytes"]) for r in rows),
            "video_Mbps": round(statistics.mean(int(r["bytes"]) for r in rows) * 8 * FPS / 1e6, 4),
            "peak_video_Mbit_165ticks": peaks["bytes"] * 8 / 1e6,
            "peak_wire_model_Mbit_165ticks": peaks["wire"] * 8 / 1e6 + 1.5}


def control(ref, paths, seconds, vmaf):
    info = summary(paths, True, FPS)
    rows = []
    for path in paths:
        with path.open() as f:
            rows.extend(csv.DictReader(f))
    if len(rows) != seconds * FPS * 2:
        raise ValueError("Incomplete VBC1 run")
    info.update(quality(ref, paths[0], vmaf))
    info["encode"] = metrics(rows, "us")
    info["decode"] = metrics(rows, "nvdec_us")
    info["total"] = metrics(rows, "total_us")
    info["missed"] = sum(int(r["missed"]) for r in rows)
    return info


def main():
    cli = argparse.ArgumentParser()
    cli.add_argument("--image", type=Path)
    cli.add_argument("--seconds", type=int, default=60)
    cli.add_argument("--runs", type=int, default=2)
    cli.add_argument("--scenes", nargs="+", default=["cuts"],
                     choices=["cuts", "zoom", "pan", "mixed", "pattern", "noise"])
    cli.add_argument("--out", type=Path, default=ROOT / "out/nv12")
    cli.add_argument("--analyze", action="store_true")
    cli.add_argument("--vmaf", action="store_true")
    cli.add_argument("--compare", action="store_true", help="ABBA with VBC1 as the control")
    a = cli.parse_args()
    if not 1 <= a.seconds <= 600 or not 1 <= a.runs <= 20:
        cli.error("Use 1..600 seconds and 1..20 runs")
    if a.compare and a.runs != 2:
        cli.error("ABBA requires two runs")
    folder = a.out.resolve()
    folder.mkdir(parents=True, exist_ok=True)
    report = {"seconds_per_run": a.seconds, "runs": a.runs,
              "image_sha256": hashlib.sha256(a.image.read_bytes()).hexdigest() if a.image else None,
              "scenes": {}}
    for scene in a.scenes:
        with tempfile.TemporaryDirectory(dir=folder) as tmp:
            ref = Path(tmp) / "input.nv12"
            if scene == "cuts":
                sequence(ref, a.image)
            else:
                generate(scene, ref, FPS, a.image)
            paths, reference = [], []
            order = ["A", "B", "B", "A"] if a.compare else ["B"] * a.runs
            for mode in order:
                if mode == "A":
                    prefix = folder / f"{scene}-vbc1-{len(reference)}"
                    if not a.analyze:
                        print(prefix.name, flush=True)
                        subprocess.run([ROOT / "build/vibecodec.exe", "vibe", ref, prefix,
                                        str(a.seconds), "--live"], check=True)
                    reference.append(prefix.with_suffix(".csv"))
                    continue
                prefix = folder / f"{scene}-{len(paths)}"
                if not a.analyze:
                    print(prefix.name, flush=True)
                    subprocess.run([BINARY, "live", ref, prefix, str(a.seconds)], check=True)
                paths.append(prefix.with_suffix(".csv"))
            result = summarize(paths, a.seconds)
            clip = paths[0].with_suffix(".vbc2")
            raw = Path(tmp) / "decoded.nv12"
            subprocess.run([BINARY, "decode", clip, raw], check=True)
            result["clip_sha256"] = hashlib.sha256(clip.read_bytes()).hexdigest()
            result.update(quality_raw(ref, raw, FPS, a.vmaf and scene != "noise"))
            if reference:
                result["control_vbc1"] = control(ref, reference, a.seconds, a.vmaf and scene != "noise")
            report["scenes"][scene] = result
            print(json.dumps(result, indent=2), flush=True)
            (folder / "result.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
