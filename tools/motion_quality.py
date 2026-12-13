"""Measure motion quality on reproducible crops, with an optional second build."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np

from vbc import ffmpeg


FRAMES = 32
MOTION = {"still": (0, 0), "slow": (4, 2), "left": (-16, 0),
          "right": (16, 0), "diag": (20, -8), "fast": (36, 6),
          "turn": (-50, -12), "cut": (12, 8)}


def generate(image, raw, native):
    w, h = (3040, 1904) if native else (960, 544)
    sw, sh = (4224, 2112) if native else (3040, 1904)
    pixels = subprocess.check_output([
        ffmpeg(), "-nostdin", "-loglevel", "error", "-filter_threads", "1",
        "-threads", "1", "-i", image, "-vf",
        f"scale={sw}:{sh}:out_color_matrix=bt709,format=nv12",
        "-frames:v", "1", "-threads", "1", "-f", "rawvideo", "-"])
    source = np.frombuffer(pixels, dtype="u1").reshape(sh * 3 // 2, sw)
    y, uv = source[:sh], source[sh:]
    scenes = ["fast"] if native else list(MOTION)
    with raw.open("wb") as file:
        for name in scenes:
            dx, dy = MOTION[name]
            x0 = 32 if native else round((1000 - (FRAMES - 1) * dx / 2) / 2) * 2
            y0 = 0 if native else round((600 - (FRAMES - 1) * dy / 2) / 2) * 2
            for k in range(FRAMES):
                x, z = x0 + k * dx, y0 + k * dy
                if name == "cut" and k >= FRAMES // 2:
                    z += 500
                frame = np.concatenate((y[z:z+h, x:x+w], uv[z//2:(z+h)//2, x:x+w]))
                # Fixed thin strokes and solid patches over the moving background.
                frame[12:40, 12:276] = 36
                frame[16:36:2, 15:180:5] = 215
                frame[18:34, 210:269] = 173
                frame[h+6:h+20, 12:276] = 128
                frame.tofile(file)
    return scenes, w, h


def psnr(mse):
    return round(10 * math.log10(255**2 / mse), 3) if mse else None


def measure(source, output, w, h):
    luma, uv, hud = [], [], []
    dark_squared = dark_pixels = 0
    for _ in range(FRAMES):
        size = h * 3 // 2 * w
        yuv, decoded = (np.fromfile(file, dtype="u1", count=size).reshape(-1, w)
                        for file in (source, output))
        if yuv.size != size or decoded.size != size:
            raise ValueError("Incomplete NV12 frame")
        squared = (yuv.astype("f") - decoded) ** 2
        luma.append(float(squared[:h].mean()))
        uv.append(float(squared[h:].mean()))
        hud.append(float(squared[12:40, 12:276].mean()))
        mask = (yuv[:h] >= 16) & (yuv[:h] <= 60)
        dark_squared += float(squared[:h][mask].sum(dtype="d"))
        dark_pixels += int(mask.sum())
    return dict(PSNR_Y=psnr(np.mean(luma)), last8=psnr(np.mean(luma[-8:])),
                chroma_psnr=psnr(np.mean(uv)), hud_psnr=psnr(np.mean(hud)),
                dark_rmse=round(math.sqrt(dark_squared / dark_pixels), 3)
                if dark_pixels else None, frames=[psnr(x) for x in luma])


def run(build, raw, out, scenes, w, h, fps, kbps):
    proc = subprocess.run([build.resolve() / "vbc2stream.exe", str(w), str(h),
                           str(fps), str(kbps), raw, out, str(FRAMES)],
                          check=True, stdout=subprocess.PIPE, text=True, timeout=600)
    stats = dict(re.findall(r"(\w+)=([\d.]+)", proc.stdout))
    count = int(stats["verified"])
    if count != FRAMES * len(scenes) or out.stat().st_size != raw.stat().st_size:
        raise ValueError("Incomplete test output")
    result = dict(verified=count, payload_mbps=float(stats["payloadMbps"]),
                  rolling_bytes=int(stats["rollingBytes"]))
    if "independent" in stats:
        result["independent"] = int(stats["independent"])
    with raw.open("rb") as source, out.open("rb") as output:
        result["scenes"] = {s: measure(source, output, w, h) for s in scenes}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--build", type=Path, default=Path(__file__).resolve().parents[1] / "build")
    parser.add_argument("--reference-build", type=Path)
    parser.add_argument("--native", action="store_true",
                        help="Run just the fast pan at 3040x1904, 165 FPS and 300 Mbps")
    args = parser.parse_args()
    fps, kbps = (165, 300000) if args.native else (60, 18000)
    with tempfile.TemporaryDirectory() as tmp:
        raw = Path(tmp) / "motion.nv12"
        scenes, w, h = generate(args.image, raw, args.native)
        report = dict(image_sha256=hashlib.sha256(args.image.read_bytes()).hexdigest(),
                      width=w, height=h, fps=fps, kbps=kbps, frames_per_scene=FRAMES)
        for tag, build in (("candidate", args.build), ("reference", args.reference_build)):
            if build:
                report[tag] = run(build, raw, Path(tmp) / (tag + ".nv12"),
                                  scenes, w, h, fps, kbps)
        print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
