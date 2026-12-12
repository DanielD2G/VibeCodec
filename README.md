# VibeCodec

VibeCodec is an experimental video codec for low-latency streaming from an NVIDIA GeForce RTX 5080 to a Lenovo Legion Tab TB323FU. Both profiles target **3040 × 1904 at 165 Hz** with 8-bit NV12 video, SDR BT.709 color, and a **300 Mbps link budget**.

- **[VBC2](VBC2.md)** runs motion prediction, residual coding, and palette coding in Vulkan compute shaders. The encoder and decoder maintain independent reference frames.
- **[VBC1](FORMAT.md)** uses low-latency HEVC Main with per-frame rate control and a command to repeat the last decoded frame. The C++ encoder accepts a Direct3D 11 texture. The receiver can use NVDEC on the RTX or MediaCodec on Android through the Java module.

For the experimental VBC2 video sender and the companion Clue Android client, see [Streaming to Clue](CAST.md). Regular game sessions still require codec negotiation and transport support on both ends. The test sender carries video only.

## Performance

### RTX 5080

In a [head-to-head benchmark](reports/SUBMS.md) with 19,800 frames per profile, VBC2 reduced median encode and decode time from **3.745 ms to 0.678 ms**. Both profiles processed the same clip under the same link budget.

| Metric | VBC1 · HEVC | VBC2 · Vulkan |
|---|---:|---:|
| Median encode + decode | 3.745 ms | 0.678 ms |
| Mean encode + decode | 3.813 ms | 0.972 ms |
| 95th percentile | 5.007 ms | 2.347 ms |
| Frames under 1 ms | 0% | 67.67% |
| Average video bitrate | 150.36 Mbps | 210.50 Mbps |
| Estimated peak link use over one second | 204.45 Mbps | 284.17 Mbps |
| VMAF | 98.595 | 99.007 |
| Luma PSNR | 46.874 dB | 44.364 dB |
| Luma SSIM | 0.993792 | 0.985140 |

The benchmark starts and ends with NV12 surfaces in GPU memory on the same PC. It includes plane conversion, the compressed data handoff, and waits for both stages to finish. It excludes capture, network transport, and display. Results vary with GPU load.

VBC2 used about 40% more video bandwidth on this clip. VMAF improved slightly, while PSNR and SSIM fell. Fine textures and the first frames after scene cuts remain challenging. The peak link estimate includes modeled overhead and a reserve. See the [raw comparison data](reports/vbc2.json).

### Legion Tab · Adreno 840

In the [standalone decoder benchmark](reports/ADRENO.md), median VBC2 decode time fell from **2.191 ms in v0.2.1 to 0.966 ms in v0.2.2**. Mean time fell from 2.250 ms to 0.981 ms. The optimized decoder produced matching frame hashes from the same compressed input.

Of 19,800 frames, 11,642 decoded in under 1 ms and 19 missed their 165 Hz deadline. The 95th percentile was 1.287 ms and the slowest frame took 21.619 ms. Clue was active during part of both runs. The benchmark measured the decoder separately from Clue's rendering path.

The [earlier tablet study](reports/LEGION.md) compares the Vulkan decoder on the Adreno 840 with Qualcomm's hardware HEVC decoder.

### VBC1 vs. the HEVC P1 baseline

In a [separate 165 Hz test](reports/live.json) on the RTX 5080, VBC1 took a median of 3.93 ms to encode and decode a frame. It missed 89 deadlines in 19,800 frames, compared with 177 for the HEVC P1 baseline. The 99th percentile rose from 5.36 ms to 5.44 ms. These timings also exclude capture, network transport, and display.

[Results and limitations](reports/RESULTADOS.md) · [Per-scene measurements](reports/gpu.json)

## Build and test on Windows

Run the PowerShell commands from the repository root. Both profiles use MSYS2 UCRT64 at `C:\msys64`, CMake, Ninja, GCC with C++20 support, and Python 3.10 or later.

- VBC2 requires an NVIDIA driver with Vulkan support and CPU-visible device-local memory.
- VBC1 requires an NVIDIA driver that supports NVENC 13.0.
- For quality benchmarks, use FFmpeg with PSNR and SSIM support. The VBC1 benchmark also uses NVDEC. Set `FFMPEG` to the executable path if needed. Omit `--vmaf` if your FFmpeg build lacks libvmaf.

### VBC2 · Vulkan

```powershell
.\tools\build-vbc2.ps1
C:\msys64\ucrt64\bin\python.exe tests\vbc2_roundtrip.py
```

To encode a raw NV12 file and reconstruct it, supply `input.nv12` at the target resolution. Each frame occupies 8,682,240 bytes. Use fresh output paths.

```powershell
.\build\vbc2.exe pack input.nv12 video.vbc2
.\build\vbc2.exe decode video.vbc2 reconstructed.nv12
```

See the [VBC2 guide](VBC2.md) for the bitstream format, API, additional benchmarks, and Android test instructions.

### VBC1 · HEVC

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

#### Test VBC1 on the tablet

The test harness runs without installing an APK. It requires Java 17 or later and ADB. The build script looks for Android SDK Platform 35 and Build Tools 36.0.0 under `ANDROID_HOME`. If the variable is unset, the script downloads both packages from Google, verifies their SHA-256 hashes, and extracts them to `build/sdk/`. It leaves the system SDK unchanged.

Run the VBC1 benchmark above first to generate the two `pattern` clips. The dry run validates both files locally. For the final command, connect the Legion Tab and authorize USB debugging. Pass `-Adb` with the path to `adb.exe` if it differs from the script default.

```powershell
.\tools\build-android.ps1
.\tools\tablet.ps1 -Scene pattern -DryRun
.\tools\tablet.ps1 -Scene pattern -Seconds 120
```

The tablet runs four 120-second passes in baseline, VBC1, VBC1, baseline order. The harness selects `c2.qti.hevc.decoder.low_latency` and rejects software decoders. It writes results to `out/tablet-*.txt` and removes the temporary test directory from the tablet. It leaves device settings unchanged and does not capture the screen. Other supported scenes are `mixed`, `zoom`, `pan`, and `noise`.

The harness measures the time from MediaCodec submission to output availability and the processing time per frame interval. It then discards the output. Measuring presentation requires a visible surface, a transport path, synchronized clocks, and SurfaceFlinger traces.

## Third-party dependencies

The five headers from [nv-codec-headers](https://github.com/FFmpeg/nv-codec-headers/tree/33a9ede8d9914299d9262539c576a15bd0a19621/include/ffnvcodec) retain their original license notices in `third_party/`. This repository excludes drivers, FFmpeg, the Android SDK, and local test footage.
