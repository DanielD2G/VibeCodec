"""Check signed motion, all phases, plane wrap and the partial last tile against scalar cubic."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
W, H, TILES = 3040, 1904, 95 * 60
SIZE = W * H * 3 // 2
WEIGHTS = [(0, 64, 0, 0), (-5, 62, 8, -1), (-7, 56, 17, -2),
           (-8, 48, 27, -3), (-6, 38, 38, -6), (-3, 27, 48, -8),
           (-2, 17, 56, -7), (-1, 8, 62, -5)]


def color(tile, channel):
    return ((tile * 71) ^ (channel * 149) ^ (tile >> 3)) & 255


def motion(tile):
    x, y = tile % 95, tile // 95
    a = (-1 if x < 47 else 1) * (tile % 32 + 1)
    b = (-1 if y < 30 else 1) * ((tile // 32) % 16 + 1)
    return a, b


def make_clip():
    palette = bytearray(16)
    vectors = bytearray(16)
    for i in range(TILES):
        palette += bytes([color(i, ch) for ch in range(3)] + [255])
        vectors += struct.pack("<hhI", *motion(i), 0)
    return (struct.pack("<4sIII", b"VBC2", 0, 4, len(palette)) + palette +
            struct.pack("<4sIII", b"VBC2", 1, 3, len(vectors)) + vectors)


def reference(x, y, ch):
    scale = 2 if ch else 1
    side = 32 // scale
    tx, ty = motion(x // side + 95 * (y // side))
    ax, fx = divmod((tx + scale - 1) // scale, 8)
    ay, fy = divmod((ty + scale - 1) // scale, 8)
    total = 2048
    for j, wy in enumerate(WEIGHTS[fy]):
        row = (y + ay + j - 1) % (H // scale) // side
        for i, wx in enumerate(WEIGHTS[fx]):
            col = (x + ax + i - 1) % (W // scale) // side
            total += wy * wx * color(row * 95 + col, ch)
    return min(255, max(0, total >> 12))


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
        clip, out = Path(folder) / "edges.vbc2", Path(folder) / "edges.nv12"
        clip.write_bytes(make_clip())
        subprocess.run([ROOT / "build/vbc2.exe", "decode", clip, out], check=True)
        with out.open("rb") as f:
            f.seek(SIZE)
            frame = f.read()
        if len(frame) != SIZE:
            raise ValueError("Wrong output size")
        env = dict(os.environ, VBC_MOBILE="1", VBC_TRACE_FRAME="1")
        for direct in (False, True):
            env.pop("VBC_DIRECT", None)
            if direct:
                env["VBC_DIRECT"] = "1"
            traced = Path(folder) / "vbc2-trace.nv12"
            subprocess.run([ROOT / "build/vbc2check.exe", clip, "0", "--trace"],
                           check=True, cwd=folder, env=env)
            if traced.read_bytes() != frame:
                raise ValueError("Mobile reconstruction differs from full-width shader")
            traced.unlink()
        for ch in range(3):
            scale = 2 if ch else 1
            side = 32 // scale
            for tile in range(TILES):
                left, top = (tile % 95) * side, (tile // 95) * side
                right = left + side - 1
                bottom = min(top + side, H // scale) - 1
                for x, y in [(left, top), (right, bottom), (right-2, top+1), (left+1, bottom-2)]:
                    address = y * W + x * scale + (W * H + ch - 1 if ch else 0)
                    if frame[address] != reference(x, y, ch):
                        raise ValueError(f"Bad interpolation at {(x,y,ch)}")
    print("68,400 scalar cubic samples passed on Y, U and V")


if __name__ == "__main__":
    main()
