"""Reconstruct tablet percentiles from original samples, including every cut."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import statistics

FPS = 165


def describe(samples):
    a = sorted(samples)
    if not a or a[0] <= 0:
        raise ValueError("No valid frame times")
    return {"ticks": len(a), "mean_ms": round(statistics.mean(a)/1e6, 5),
            **{f"p{q}_ms": round(a[math.ceil(len(a)*q/100)-1]/1e6, 5) for q in (50, 95, 99)},
            "max_ms": round(a[-1]/1e6, 5), "sub_ms": sum(x < 1000000 for x in a),
            "over_period": sum(x*FPS > 1000000000 for x in a)}


def analyze(folder):
    text = (folder / "log.txt").read_text(encoding="utf-8-sig")
    sections = re.split(r"^leg=", text, flags=re.M)
    meta = re.search(r"model=(\w+) seconds=(\d+) frames=(\d+) digest=(\w+)", sections[0])
    if not meta:
        raise ValueError("Missing PC reference")
    model, seconds, frames, expected = meta.groups()
    count = int(seconds)*FPS
    profiles = ["vbc1", "vbc2", "vbc2", "vbc1"] if "hevc.vbc " in sections[0] else ["vbc2"]
    if len(sections) != 1 + len(profiles):
        raise ValueError("Incomplete trial")
    report = {"model": model, "fps": FPS, "seconds_per_leg": int(seconds),
              "frames_in_clip": int(frames), "reference_digest": expected,
              "files_sha256": dict(re.findall(r"^(\S+) ([A-Fa-f0-9]{64})$", sections[0], re.M)),
              "legs": [], "profiles": {}}
    combined, queued = {}, []
    for i, (block, codec) in enumerate(zip(sections[1:], profiles)):
        label = f"{i}-{codec}"
        if not block.startswith(label + "\n"):
            raise ValueError("Unexpected order of trials")
        if codec == "vbc2" and f"frames={frames} digest={expected}\n" not in block:
            raise ValueError("Tablet reconstruction differs from PC")
        if codec == "vbc1" and "codec=c2.qti.hevc.decoder.low_latency" not in block:
            raise ValueError("Unexpected HEVC decoder")
        path = folder / (label + ".csv")
        with path.open() as f:
            rows = list(csv.DictReader(f))
        if len(rows) != count or any(int(row["tick"]) != i for i, row in enumerate(rows)):
            raise ValueError("Missing sample")
        kinds = {0, 1} if codec == "vbc1" else {3, 4, 5}
        if any(int(row["kind"]) not in kinds for row in rows):
            raise ValueError("Unexpected frame type or HOLD")
        if codec == "vbc1":
            queued.extend(int(row["queue_ns"]) for row in rows)
        if f"ticks={count} " not in block:
            raise ValueError("Device frame count mismatch")
        times = [int(row["service_ns"]) for row in rows]
        info = describe(times)
        for field in ("sub_ms", "over_period"):
            if f"{field}={info[field]}" not in block.splitlines()[-1].split():
                raise ValueError("Device counter mismatch")
        info["late"] = int(re.search(r"\blate=(\d+)", block)[1])
        if not 0 <= info["late"] <= count:
            raise ValueError("Bad deadline count")
        info["name"] = label
        info["samples_sha256"] = hashlib.sha256(path.read_bytes()).hexdigest()
        for field in ("mWakefulness", "temperature", "Thermal Status"):
            status = re.search(field + r"[:=]\s*(\w+)", block)
            if status:
                info[field] = status[1]
        report["legs"].append(info)
        combined.setdefault(codec, []).extend(rows)
    for codec, rows in combined.items():
        info = describe([int(row["service_ns"]) for row in rows])
        info["late"] = sum(x["late"] for x in report["legs"] if x["name"].endswith(codec))
        if codec == "vbc1":
            info["queue_to_output"] = describe(queued)
        else:
            info["modes"] = {}
            for mode, name in [(3, "motion"), (4, "palette"), (5, "intra")]:
                samples = [int(r["service_ns"]) for r in rows if int(r["kind"]) == mode]
                if samples:
                    info["modes"][name] = describe(samples)
        report["profiles"][codec] = info
    return report


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("folder", type=Path)
    args = cli.parse_args()
    result = analyze(args.folder)
    print(json.dumps(result["profiles"], indent=2))
    (args.folder / "result.json").write_text(json.dumps(result, indent=2) + "\n")
