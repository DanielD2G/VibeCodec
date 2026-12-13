<h1 align="center">
  <img src="docs/banner.svg" width="100%" alt="VibeCodec — Low-latency video for game streaming"/>
</h1>

<p align="center">
  <a href="#quick-start"><strong>Quick start</strong></a> &nbsp;·&nbsp;
  <a href="#benchmarks">Benchmarks</a> &nbsp;·&nbsp;
  <a href="#codec-profiles">Codec profiles</a> &nbsp;·&nbsp;
  <a href="#android">Android</a> &nbsp;·&nbsp;
  <a href="CAST.md">Clue sender</a>
</p>

At **165 Hz**, a new frame is due every **6.06 ms**. VibeCodec explores how much of that time a game stream can leave for capture, transport, and display. It targets **3040 × 1904** video on the GeForce RTX 5080 and Lenovo Legion Tab TB323FU, with a **300 Mbps** link budget.

### Paired streaming in Clue

The [VBC2 streaming profile](STREAM.md) uses the selected resolution, frame rate and bitrate for each session. The standalone file benchmarks below use the original fixed profile. Their timings predate this transport.

## Benchmarks

![Median times on the RTX 5080 fell from 3.745 to 0.678 ms for encode and decode. On the Adreno 840, VBC2 decode alone fell from 2.191 to 0.966 ms.](docs/latency.svg)

Each result covers **19,800 frames**. The left chart compares two codecs on one PC. The right chart compares two versions of the standalone tablet decoder. Both tests exclude capture, network transport, and display.

### RTX 5080 · Encode and decode

VBC2 cut median processing time by **81.9%** on the same clip. It used about **40% more video bandwidth** than VBC1. Both profiles stayed within the modeled link budget.

| Metric | VBC1 · HEVC | VBC2 · Vulkan |
|:---|---:|---:|
| Median | 3.745 ms | **0.678 ms** |
| Mean | 3.813 ms | 0.972 ms |
| 95th percentile | 5.007 ms | 2.347 ms |
| Frames under 1 ms | 0% | 67.67% |
| Average video bitrate | 150.36 Mbps | 210.50 Mbps |
| Estimated peak link use over one second | 204.45 Mbps | 284.17 Mbps |

<details>
<summary><strong>Picture quality and test method</strong></summary>

| Metric | VBC1 · HEVC | VBC2 · Vulkan |
|:---|---:|---:|
| VMAF | 98.595 | 99.007 |
| Luma PSNR | 46.874 dB | 44.364 dB |
| Luma SSIM | 0.993792 | 0.985140 |

VMAF improved slightly, while PSNR and SSIM fell. Fine textures and the first frames after scene cuts remain challenging. These results apply to the test clip. Visual quality and processing time vary with content and GPU load.

The test alternated four 60-second runs in VBC1, VBC2, VBC2, VBC1 order. Each frame started and ended in GPU memory as an NV12 surface. Timings include plane conversion, the compressed data handoff, and waits for both stages to finish. The link estimate uses a rolling 165-frame window and accounts for parity, padding, and a reserve.

In a [separate HEVC test](reports/live.json), VBC1 took a median of 3.93 ms to encode and decode a frame. It missed 89 deadlines in 19,800 frames, compared with 177 for the HEVC P1 baseline. The 99th percentile rose from 5.36 ms to 5.44 ms.

[HEVC results](reports/RESULTADOS.md) · [Per-scene data](reports/gpu.json)

</details>

[RTX benchmark report](reports/SUBMS.md) · [Raw data](reports/vbc2.json)

### Adreno 840 · Standalone decode

On the Legion Tab, VBC2 v0.2.2 decoded **11,642 of 19,800 frames in under 1 ms**. The median fell by 55.9% compared with v0.2.1. The slowest frame took longer, and 19 frames missed the 165 Hz deadline.

| Metric | VBC2 v0.2.1 | VBC2 v0.2.2 |
|:---|---:|---:|
| Median | 2.191 ms | **0.966 ms** |
| Mean | 2.250 ms | 0.981 ms |
| 95th percentile | 2.902 ms | 1.287 ms |
| Maximum | 10.349 ms | 21.619 ms |
| Missed deadlines | 324 | 19 |

The tablet replayed the same compressed input in both versions. All 165 reconstructed frame hashes matched the RTX reference. Clue ran during part of both v0.2.2 passes, but the benchmark timed a separate decoder.

[Adreno benchmark report](reports/ADRENO.md) · [Raw data](reports/adreno.json) · [Qualcomm HEVC comparison](reports/LEGION.md)

## Quick start

Run these commands in PowerShell on Windows. The first test generates its own frames, so you can try VBC2 without a video file or a tablet.

**Requirements** — MSYS2 UCRT64 at `C:\msys64`, GCC with C++20 support, CMake 3.21+, Ninja, Python 3.10+, and an NVIDIA Vulkan driver with CPU-visible device-local memory.

```powershell
git clone https://github.com/DanielD2G/VibeCodec.git
cd VibeCodec
.\tools\build-vbc2.ps1
C:\msys64\ucrt64\bin\python.exe tests\vbc2_roundtrip.py
```

The build script downloads and verifies the Vulkan tools, compiles the compute shaders, and runs CTest. The round-trip test checks that the standalone decoder matches the encoder's reconstruction and rejects malformed input.

**Expected output**

```text
VBC2 standalone decode, masks and invalid input checks passed
```

### Try your own clip

Use a raw, tightly packed **3040 × 1904** NV12 file with 8-bit SDR BT.709 color. Each frame occupies 8,682,240 bytes. Choose new output paths.

```powershell
.\build\vbc2.exe pack input.nv12 video.vbc2
.\build\vbc2.exe decode video.vbc2 reconstructed.nv12
```

## Codec profiles

| Profile | How it works | Reference |
|:---|:---|:---|
| **VBC2 paired v3** | Negotiated SDR video, compact tile directories and motion-compensated residuals. Requires a matching Clue client and host. | [Streaming profile and tests](STREAM.md) |
| **VBC2** | Vulkan compute shaders handle motion prediction, residuals, and palettes. The encoder and decoder maintain independent reference frames. | [Format and API](VBC2.md) |
| **VBC1** | A Direct3D 11 texture feeds a low-latency HEVC Main encoder with per-frame rate control and a repeat command. Decode with NVDEC or Android MediaCodec. | [Format and API](FORMAT.md) |

<details>
<summary><strong>Build VBC1 and run the HEVC benchmarks</strong></summary>

Use an NVIDIA driver that supports NVENC 13.0. For quality measurements, use FFmpeg with NVDEC, PSNR, and SSIM support. Set `FFMPEG` to the executable path if needed. Omit `--vmaf` if your FFmpeg build lacks libvmaf.

```powershell
.\tools\build.ps1
C:\msys64\ucrt64\bin\python.exe tests\roundtrip.py
C:\msys64\ucrt64\bin\python.exe tools\bench.py --scenes pattern noise --vmaf
.\build\vibedecode.exe out\pattern-vibe-0.vbc out\check.csv 3
```

The benchmark writes its results to `out/`. Each VBC file contains the first full pass. CSV files cover every pass. Raw HEVC files contain only coded pictures and omit the duration of repeated frames. The benchmark preloads 1 to 256 NV12 frames into GPU memory. A 165-frame sequence uses about 1.43 GB for the source alone, plus driver resources.

#### Encode and reconstruct a VBC1 file

The `encode` command reads raw NV12 from standard input and writes VBC1 to standard output. This example uses Python to preserve binary data when redirecting streams from PowerShell. It expects the same `input.nv12` layout as VBC2.

```powershell
$python = "C:\msys64\ucrt64\bin\python.exe"
& $python -c "import subprocess as s; s.run(['build/vibecodec.exe','encode'],stdin=open('input.nv12','rb'),stdout=open('video.vbc','wb'),check=True)"
& $python tools\vbc.py video.vbc reconstructed-vbc1.nv12
```

The reference reader uses temporary files to reconstruct every frame, including repeats. Add `--cpu` to compare against software decoding. For real-time use, call the C++ or Java API directly. Benchmarks that start with GPU textures exclude the cost of reading from standard input.

</details>

## Android

**VBC2** uses a standalone ARM64 receiver on the Legion Tab. Follow the [Android build and benchmark instructions](VBC2.md) to compare it with hardware HEVC decoding.

**Clue** has an experimental [VBC2 video sender](CAST.md) for the companion front-buffer client. It supports a test clip over a trusted LAN or desktop mirroring over an ADB tunnel. The test channel carries video only. Use non-sensitive clips on Wi-Fi because the TCP test transport is unencrypted.

<details>
<summary><strong>Test the VBC1 MediaCodec receiver without installing an APK</strong></summary>

The test harness requires Java 17 or later and ADB. The build script looks for Android SDK Platform 35 and Build Tools 36.0.0 under `ANDROID_HOME`. If the variable is unset, the script downloads both packages from Google, verifies their SHA-256 hashes, and extracts them to `build/sdk/`. It leaves the system SDK unchanged.

Run the VBC1 benchmark above first to generate the two `pattern` clips. The dry run validates both files locally. For the final command, connect the Legion Tab and authorize USB debugging. Pass `-Adb` with the path to `adb.exe` if it differs from the script default.

```powershell
.\tools\build-android.ps1
.\tools\tablet.ps1 -Scene pattern -DryRun
.\tools\tablet.ps1 -Scene pattern -Seconds 120
```

The tablet runs four 120-second passes in baseline, VBC1, VBC1, baseline order. The harness selects `c2.qti.hevc.decoder.low_latency` and rejects software decoders. It writes results to `out/tablet-*.txt` and removes the temporary test directory from the tablet. It leaves device settings unchanged and does not capture the screen. Other supported scenes are `mixed`, `zoom`, `pan`, and `noise`.

The harness measures the time from MediaCodec submission to output availability and the processing time per frame interval. It then discards the output. Measuring presentation requires a visible surface, a transport path, synchronized clocks, and SurfaceFlinger traces.

</details>

## Third-party dependencies

The five headers from [nv-codec-headers](https://github.com/FFmpeg/nv-codec-headers/tree/33a9ede8d9914299d9262539c576a15bd0a19621/include/ffnvcodec) retain their original license notices in `third_party/`. This repository excludes drivers, FFmpeg, the Android SDK, and local test footage.
