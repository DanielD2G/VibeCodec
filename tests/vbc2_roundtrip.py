"""Native-size palette bit-packing regression, independent GPU receiver and malformed records."""
import hashlib
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / "build/vbc2.exe"
SIZE = 3040 * 1904 * 3 // 2


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as source:
        for data in iter(lambda: source.read(1024 * 1024), b""):
            result.update(data)
    return result.digest()


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
        tmp = Path(folder)
        original, prefix = tmp / "source.nv12", tmp / "test"
        flat = bytearray([16]) * (3040 * 1904) + bytearray([128]) * (3040 * 952)
        # Adjacent different 16-bit masks share one word. The upper half must
        # not bleed into the lower half while expanding its 1-bit indices.
        for y in range(32):
            for x in range(32):
                flat[y*3040+x] = 210 if ((x*11 + y*7) % 13) < 5 else 16
        rng = random.Random(63)
        with original.open("wb") as out:
            out.write(flat)
            for _ in range(5):
                out.write(rng.randbytes(SIZE))
            out.write(flat)
        subprocess.run([BINARY, "encode", original, prefix], check=True)
        clip = prefix.with_suffix(".vbc2")
        decoded = tmp / "decoded.nv12"
        subprocess.run([BINARY, "decode", clip, decoded], check=True)
        if decoded.stat().st_size != 7 * SIZE or digest(decoded) != digest(prefix.with_suffix(".nv12")):
            raise ValueError("Standalone receiver differs from closed loop")
        with decoded.open("rb") as stream:
            if stream.read(SIZE) != flat:
                raise ValueError("Palette mask mismatch")
        packed = tmp / "single-buffer.vbc2"
        subprocess.run([BINARY, "pack", original, packed], check=True)
        subprocess.run([BINARY, "decode", packed, decoded], check=True)
        if decoded.stat().st_size != 7 * SIZE:
            raise ValueError("Streaming frame count")
        with decoded.open("rb") as stream:
            if stream.read(SIZE) != flat:
                raise ValueError("Packed palette mismatch")
        blob = clip.read_bytes()
        for corrupted in (blob[:8], blob[:-1], b"VBC1" + blob[4:],
                          blob[:4] + struct.pack("<I", 17) + blob[8:],
                          blob[:12] + b"\\xff"*4 + blob[16:]):
            bad = tmp / "bad.vbc2"
            bad.write_bytes(corrupted)
            result = subprocess.run([BINARY, "decode", bad, tmp / "bad.nv12"], capture_output=True)
            if result.returncode != 1 or b"Error:" not in result.stderr:
                raise ValueError("Bad packet must produce a clean rejection")
        print("VBC2 standalone decode, masks and invalid input checks passed")


if __name__ == "__main__":
    main()
