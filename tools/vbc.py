"""VBC1 reference reader. NVDEC or software HEVC, with exact display ticks."""
import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

WIDTH, HEIGHT, FPS = 3040, 1904, 165
RAW = WIDTH * HEIGHT * 3 // 2
HEADER = struct.Struct("<4sIII")
MAX_FRAME = 2 * 1024 * 1024  # also permit unconstrained baseline samples


def ffmpeg():
    return (os.getenv("FFMPEG") or shutil.which("ffmpeg") or
            r"C:\Program Files\Virtual Desktop Streamer\ffmpeg.exe")


def records(stream):
    expected = 0
    while header := stream.read(HEADER.size):
        if len(header) != HEADER.size:
            raise ValueError("Truncated VBC1 header")
        magic, seq, kind, size = HEADER.unpack(header)
        if magic != b"VBC1" or seq != expected or kind > 2:
            raise ValueError("Invalid header or broken sequence")
        if (seq == 0 and kind != 0) or (kind == 2) != (size == 0) or size > MAX_FRAME:
            raise ValueError("Invalid VBC1 picture")
        data = stream.read(size)
        if len(data) != size:
            raise ValueError("Truncated picture")
        if kind != 2 and not data.startswith((b"\x00\x00\x01", b"\x00\x00\x00\x01")):
            raise ValueError("Expected HEVC Annex B")
        yield kind, data
        expected = (expected + 1) & 0xffffffff
    if not stream.tell():
        raise ValueError("Empty input")


def decode(source, output, gpu=True):
    """Offline unpack. Decode one surface per coded picture, hold it for repeats."""
    source, output = Path(source), Path(output)
    if source.resolve() == output.resolve():
        raise ValueError("Input equals output")
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        path = Path(temp)
        kinds = bytearray()
        with source.open("rb") as stream, (path / "stream.hevc").open("wb") as file:
            for kind, data in records(stream):
                kinds.append(kind)
                file.write(data)
        hw = ["-hwaccel", "cuda", "-hwaccel_output_format", "cuda"] if gpu else []
        vf = ["-vf", "hwdownload,format=nv12"] if gpu else []
        cmd = [ffmpeg(), "-v", "error", "-xerror", *hw, "-f", "hevc", "-i",
               str(path / "stream.hevc"), *vf, "-fps_mode", "passthrough",
               "-pix_fmt", "nv12", "-f", "rawvideo", str(path / "raw")]
        subprocess.run(cmd, check=True)
        if (path / "raw").stat().st_size != (len(kinds) - kinds.count(2)) * RAW:
            raise ValueError("Decoder picture count or resolution mismatch")
        if 2 not in kinds:
            os.replace(path / "raw", output)
        else:
            with (path / "raw").open("rb") as raw, (path / "expanded").open("wb") as out:
                for kind in kinds:
                    if kind != 2:
                        picture = raw.read(RAW)
                    out.write(picture)
            os.replace(path / "expanded", output)
        return len(kinds)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source")
    parser.add_argument("output")
    parser.add_argument("--cpu", action="store_true")
    args = parser.parse_args()
    print(decode(args.source, args.output, not args.cpu), "ticks")
