"""Matched GPU-resident A/B tests and offline quality on reconstructed NV12."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import statistics as stats
import subprocess
import tempfile

from vbc import FPS, RAW, decode, ffmpeg

SIZE = "3040x1904"
ROOT = Path(__file__).resolve().parents[1]
FF = [ffmpeg(), "-nostdin", "-hide_banner", "-y"]
RAW_IN = ["-f", "rawvideo", "-video_size", SIZE, "-pixel_format", "nv12", "-framerate", str(FPS)]


def generate(scene, path, count, image):
    source = ["-f", "lavfi", "-i", f"testsrc2=s={SIZE}:r={FPS}"]
    vf = "format=yuv420p"
    if scene == "noise":
        source[-1] = f"color=color=gray:size={SIZE}:rate={FPS}"
        vf += ",noise=alls=100:allf=t+u:all_seed=17"
    elif scene == "pattern":
        vf += ",scroll=h=0.002631579:v=0.00210084"
    else:
        if not image:
            raise ValueError("Use --image for pan, zoom and mixed")
        source = ["-i", str(image)]
        vf = f"scale=3040:1904:out_color_matrix=bt709,format=yuv420p,loop=-1:1:0"
        if scene == "pan":
            vf += ",scroll=h=0.005263158"
        else:
            vf += f",zoompan=z='1.25+0.002*on':x='on*4':y='on*2':s={SIZE}:d=1:fps={FPS}"
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        dst = Path(tmp) / "frames" if scene == "mixed" else path
        subprocess.run([*FF, "-v", "error", *source, "-vf", vf + ",format=nv12",
                        "-frames:v", str(count), "-f", "rawvideo", str(dst)], check=True)
        if scene == "mixed":
            # 135 unique renders per 165 ticks, like a GPU-limited game.
            with dst.open("rb") as src, path.open("wb") as out:
                last = -1
                for n in range(count):
                    index = n * 135 // FPS
                    if index != last:
                        img = src.read(RAW)
                        last = index
                    out.write(img)
    if path.stat().st_size != count * RAW:
        raise ValueError("Bad reference length")


def quality(ref, prefix, vmaf):
    with tempfile.TemporaryDirectory(dir=ref.parent) as tmp:
        raw = Path(tmp) / "decoded"
        count = decode(prefix.with_suffix(".vbc"), raw)
        return quality_raw(ref, raw, count, vmaf)


def quality_raw(ref, raw, count, vmaf):
    if raw.stat().st_size != ref.stat().st_size:
        raise ValueError("Different duration")
    common = ("setparams=range=limited:colorspace=bt709:color_primaries=bt709:"
              "color_trc=bt709,format=yuv420p")
    graph = (f"[0:v]{common},split[a][b];[1:v]{common},split[c][d];"
             "[a][c]psnr=shortest=1[p];[b][d]ssim=shortest=1[s]")
    cmd = [*FF, "-v", "info", *RAW_IN, "-i", str(raw), *RAW_IN, "-i", str(ref)]
    proc = subprocess.run([*cmd, "-filter_complex", graph, "-map", "[p]", "-map", "[s]",
                           "-f", "null", "-"], capture_output=True, text=True, check=True)
    metrics = {"reconstructed": count}
    for metric, pattern in [("PSNR_Y", r"PSNR y:([\d.]+)"), ("SSIM_Y", r"SSIM Y:([\d.]+)")]:
        metrics[metric] = float(re.search(pattern, proc.stderr).group(1))
    if vmaf:
        graph = f"[0:v]{common}[l];[1:v]{common}[r];[l][r]libvmaf=n_threads=8"
        proc = subprocess.run([*cmd, "-filter_complex", graph, "-f", "null", "-"],
                              capture_output=True, text=True, check=True)
        metrics["VMAF"] = float(re.search(r"VMAF score: ([\d.]+)", proc.stderr).group(1))
    return metrics


def timing(rows):
    times = sorted(float(r["us"]) / 1000 for r in rows)
    coded = [float(r["us"]) / 1000 for r in rows if r["hold"] == "0"]
    n = len(times)
    result = {"ticks": n, "mean_ms": round(stats.mean(times), 4),
              "coded_mean_ms": round(stats.mean(coded), 4),
              "over_period": sum(t > 1000 / FPS for t in times),
              "max_ms": round(times[-1], 4)}
    for p in [50, 95, 99]:
        result[f"p{p}_ms"] = round(times[math.ceil(n * p / 100) - 1], 4)
    return result


def summary(files, custom, frames):
    rows = []
    video_peak = wire_peak = 0
    for file in files:
        with file.open() as f:
            run = list(csv.DictReader(f))
        video, wire = 0, 0
        for i, r in enumerate(run):
            video += int(r["bytes"])
            wire += int(r["wire"])
            if i >= FPS:
                video -= int(run[i - FPS]["bytes"])
                wire -= int(run[i - FPS]["wire"])
            video_peak = max(video, video_peak)
            wire_peak = max(wire, wire_peak)
        rows.extend(run)
    if custom and (8 * video_peak > 238988000 or 8 * wire_peak > 298500000):
        raise ValueError("Rolling budget violation")
    result = {**timing(rows),
              "peak_video_Mbit_165ticks": video_peak * 8 / 1e6,
              "peak_wire_model_Mbit_165ticks": wire_peak * 8 / 1e6 + 1.5,
              "video_Mbps": round(sum(int(r["bytes"]) for r in rows) * 8 * FPS / 1e6 / len(rows), 3),
              "quality_clip_Mbps": round(files[0].with_suffix(".vbc").stat().st_size * 8 * FPS /
                                         (1e6 * frames), 3),
              "max_record_B": max(int(r["bytes"]) for r in rows)}
    for k in ("duplicate", "hold", "skipped", "key"):
        result[k] = sum(int(r[k]) for r in rows)
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--image", type=Path)
    parser.add_argument("--scenes", nargs="+", default=["pattern", "noise"],
                        choices=["pattern", "noise", "pan", "zoom", "mixed"])
    parser.add_argument("--profiles", nargs="+", default=["baseline", "vibe"],
                        choices=["baseline", "vibe", "detail"])
    parser.add_argument("--frames", type=int, default=165)
    parser.add_argument("--loops", type=int, default=4)
    parser.add_argument("--runs", type=int, default=2)
    parser.add_argument("--vmaf", action="store_true")
    parser.add_argument("--out", type=Path, default=ROOT / "out")
    args = parser.parse_args()
    if not 1 <= args.frames <= 256 or args.runs < 1 or args.loops < 1:
        parser.error("Invalid count")
    folder = args.out.resolve()
    folder.mkdir(exist_ok=True, parents=True)
    report = {"frames": args.frames, "loops": args.loops, "runs": args.runs,
              "ffmpeg": subprocess.check_output([ffmpeg(), "-version"], text=True).splitlines()[0],
              "image_sha256": hashlib.sha256(args.image.read_bytes()).hexdigest() if args.image else None,
              "scenes": {}}
    for scene in args.scenes:
        print(scene, flush=True)
        reference_dir = tempfile.TemporaryDirectory(dir=folder)
        ref = Path(reference_dir.name) / (scene + ".nv12")
        generate(scene, ref, args.frames, args.image)
        files = {p: [] for p in args.profiles}
        scores = report["scenes"][scene] = {}
        for run in range(args.runs):
            for profile in (args.profiles if run % 2 == 0 else reversed(args.profiles)):
                name = folder / f"{scene}-{profile}-{run}"
                subprocess.run([ROOT / "build/vibecodec.exe", profile, ref, name, str(args.loops)], check=True)
                files[profile].append(name.with_suffix(".csv"))
        decode_times = {p: [] for p in args.profiles}
        for run in range(args.runs):
            for profile in (args.profiles if run % 2 == 0 else reversed(args.profiles)):
                path = files[profile][run]
                decoded = path.with_suffix(".decode.csv")
                subprocess.run([ROOT / "build/vibedecode.exe", path.with_suffix(".vbc"),
                                decoded, str(args.loops)], check=True)
                with decoded.open() as f:
                    decode_times[profile].extend(csv.DictReader(f))
        for profile, paths in files.items():
            info = summary(paths, profile != "baseline", args.frames)
            if len(decode_times[profile]) != info["ticks"]:
                raise ValueError("Incomplete NVDEC run")
            info["nvdec"] = timing(decode_times[profile])
            info.update(quality(ref, paths[0], args.vmaf and scene != "noise"))
            scores[profile] = info
            print(profile, info, flush=True)
        (folder / "result.json").write_text(json.dumps(report, indent=2) + "\n")
        reference_dir.cleanup()


if __name__ == "__main__":
    main()
