"""Clocked D3D11 -> NVENC -> NVDEC, one frame in flight, no network or display."""
import argparse
import csv
import json
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile
from bench import FPS, ROOT, generate, quality, summary, timing


def sequence(ref, image):
    with tempfile.TemporaryDirectory(dir=ref.parent) as tmp, ref.open("wb") as out:
        for scene in ("zoom", "pattern", "pan"):
            part = Path(tmp) / "part.nv12"
            generate(scene, part, FPS // 3, image)
            with part.open("rb") as data:
                shutil.copyfileobj(data, out)


def main():
    cli = argparse.ArgumentParser()
    cli.add_argument("--image", type=Path, required=True)
    cli.add_argument("--seconds", type=int, default=60, help="duration of each ABBA leg")
    cli.add_argument("--out", type=Path, default=ROOT / "out/live")
    cli.add_argument("--vmaf", action="store_true")
    cli.add_argument("--analyze", action="store_true", help="reuse existing ABBA CSV and VBC files")
    args = cli.parse_args()
    if not 1 <= args.seconds <= 600:
        cli.error("Seconds must be 1..600")
    folder = args.out.resolve()
    folder.mkdir(exist_ok=True, parents=True)
    paths = {"baseline": [], "vibe": []}
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        ref = Path(tmp) / "sequence.nv12"
        sequence(ref, args.image)
        for i, name in enumerate(("baseline", "vibe", "vibe", "baseline")):
            dest = folder / f"{name}-{i}"
            if not args.analyze:
                print(f"Leg {i+1}/4: {name}", flush=True)
                subprocess.run([ROOT / "build/vibecodec.exe", name, ref, dest, str(args.seconds),
                                "--live"], check=True)
            paths[name].append(dest.with_suffix(".csv"))
        metrics = {name: quality(ref, files[0], args.vmaf) for name, files in paths.items()}
    report = {}
    for name, files in paths.items():
        info = summary(files, name == "vibe", FPS)
        info.update(metrics[name])
        rows = []
        for path in files:
            with path.open() as f:
                rows.extend(csv.DictReader(f))
        if len(rows) != FPS * args.seconds * 2:
            raise RuntimeError("Incomplete live run")
        for k in ("nvdec_us", "total_us"):
            info[k[:-3]] = timing([{**r, "us": r[k]} for r in rows])
        info["missed"] = sum(int(r["missed"]) for r in rows)
        info["missed_on_cut"] = sum(int(r["missed"]) for r in rows if int(r["frame"]) % 55 == 0)
        info["start_lag_ms"] = round(statistics.mean(float(r["start_lag_us"]) for r in rows) / 1000, 4)
        report[name] = info
    print(json.dumps(report, indent=2))
    (folder / "result.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
