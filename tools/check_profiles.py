"""Exercise paired profiles with independent Vulkan references and injected loss."""
import argparse
import subprocess
import tempfile
from pathlib import Path

from vbc import ffmpeg

# Width, height, frames/second, link kbps, frames, recovery interval.
CASES = (
    (320, 180, 24, 10000, 54, 12),
    (638, 358, 60, 20000, 9, 4),
    (1280, 720, 90, 35000, 8, 3),
    (1920, 1080, 60, 50000, 8, 1),
    (2560, 1600, 120, 80000, 6, 4),
    (3040, 1904, 165, 82987, 6, 3),
    (3840, 2160, 120, 250000, 5, 3),
    (4096, 2048, 240, 300000, 5, 3),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path(__file__).resolve().parents[1] / "build")
    args = parser.parse_args()
    exe = args.build.resolve() / "vbc2stream.exe"
    with tempfile.TemporaryDirectory() as folder:
        src, dst = (Path(folder) / name for name in ("src.nv12", "decoded.nv12"))
        for w, h, fps, kbps, n, interval in CASES:
            print(f"{w}x{h} @ {fps} FPS, {kbps} kbps", flush=True)
            subprocess.run([
                ffmpeg(), "-nostdin", "-loglevel", "error", "-filter_threads", "1",
                "-f", "lavfi", "-i", f"testsrc2=size={w}x{h}:rate={fps}",
                "-frames:v", str(n), "-pix_fmt", "nv12", "-threads", "1",
                "-f", "rawvideo", "-y", src,
            ], check=True, timeout=60)
            subprocess.run([exe, str(w), str(h), str(fps), str(kbps), src, dst, str(interval)],
                           check=True, timeout=180)
            if dst.stat().st_size != w * h * 3 // 2 * n:
                raise RuntimeError("Output size mismatch")


if __name__ == "__main__":
    main()
