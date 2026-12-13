"""Run the paired VBC2 benchmark on one second of motion at panel resolution."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np

import bench


def score(source, decoded):
    """Full-frame FFmpeg metrics and a fixed stride-3 YUV sample."""
    shape = (165, 1904 * 3 // 2, 3040)
    reference, output = (np.memmap(p, dtype="u1", mode="r", shape=shape)
                         for p in (source, decoded))
    chroma = dark = change = 0.0
    count = pairs = 0
    previous = previous_mask = None
    rows = (1904 + 2) // 3
    for raw, recon in zip(reference, output):
        yuv = raw[::3, ::3].astype("f")
        error = recon[::3, ::3].astype("f") - yuv
        y = error[:rows]
        mask = (yuv[:rows] >= 16) & (yuv[:rows] <= 60)
        chroma += float(np.mean(error[rows:] ** 2))
        dark += float(np.sum(y[mask] ** 2))
        count += int(mask.sum())
        if previous is not None:
            common = mask & previous_mask
            change += float(np.sum((y - previous)[common] ** 2))
            pairs += int(common.sum())
        previous, previous_mask = y, mask
    result = bench.quality_raw(source, decoded, 165, False)
    result.update(chroma_psnr=float(10 * np.log10(255**2 * 165 / chroma)) if chroma else None,
                  dark_rmse=(dark / count)**0.5 if count else None,
                  dark_temporal_error=(change / pairs)**0.5 if pairs else None)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--scenes", nargs="+", choices=("pan", "zoom", "mixed"),
                        default=["pan", "zoom", "mixed"])
    args = parser.parse_args()
    results = {"image_sha256": hashlib.sha256(args.image.read_bytes()).hexdigest()}
    for scene in args.scenes:
        with tempfile.TemporaryDirectory() as tmp:
            raw, out = (Path(tmp) / name for name in ("input.nv12", "output.nv12"))
            bench.generate(scene, raw, 165, args.image)
            proc = subprocess.run([bench.ROOT / "build/vbc2stream.exe", "3040", "1904",
                                   "165", "300000", raw, out, "0"],
                                  stdout=subprocess.PIPE, text=True, check=True, timeout=600)
            values = score(raw, out)
            values["payload_mbps"] = float(re.search(r"payloadMbps=([\d.]+)", proc.stdout)[1])
            values["link_mbps"] = 1.5 + 8e-6 * int(re.search(r"rollingBytes=(\d+)", proc.stdout)[1])
            results[scene] = values
    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()
