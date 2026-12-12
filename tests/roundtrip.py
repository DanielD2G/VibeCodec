"""GPU integration test. Needs the Release binaries, driver and FFmpeg."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from vbc import RAW, records, decode


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        folder = Path(tmp)
        source = bytes([70]) * (RAW * 2 // 3) + bytes([128]) * (RAW // 3)
        changed = bytearray(source)
        for row in range(400):
            changed[row * 3040:row * 3040 + 800] = bytes([195]) * 800
        path = folder / "test.vbc"
        with path.open("wb") as out:
            subprocess.run([ROOT / "build/vibecodec.exe", "encode"],
                           input=source * 3 + changed * 2, stdout=out, check=True)
        with path.open("rb") as f:
            kinds = [kind for kind, _ in records(f)]
            if kinds != [0, 2, 2, 1, 2]:
                raise ValueError(kinds)
        subprocess.run([ROOT / "build/vibedecode.exe", path, folder / "timing.csv", "1"], check=True)
        for name in ("gpu", "cpu"):
            if decode(path, folder / name, gpu=(name == "gpu")) != 5:
                raise ValueError("Unexpected frame count")
        data = (folder / "gpu").read_bytes()
        if data != (folder / "cpu").read_bytes():
            raise ValueError("NVDEC and software output differ")
        first, last = data[:RAW], data[-RAW:]
        if first == last or data != first * 3 + last * 2:
            raise ValueError("HOLD duration or frame content mismatch")
        print("GPU and CPU reconstructions match for five display ticks")


if __name__ == "__main__":
    main()
