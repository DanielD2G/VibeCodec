# VBC2 paired streaming

The Clue client and host negotiate version 2 for each connection. Existing standalone VBC2 files and the TCP benchmark retain their original format.

## Choosing a profile

Choose **VibeCodec (VBC2)** under **Settings → Stream → Video codec** on a supported, paired client. Set resolution, frame rate and bitrate as usual. Per-game overrides take precedence. Reconnect to change profiles. The transport carries 8-bit SDR in BT.709 limited range, with 4:2:0 chroma.

| Example | FPS | Link budget | Use |
|:---|---:|---:|:---|
| 1920 × 1080 | 60 | 50 Mbps | Basic connectivity |
| 2560 × 1600 | 120 | 300 Mbps | More bits per pixel in moving scenes |
| 3040 × 1904 | 165 | 300 Mbps | Native Legion Tab benchmark |
| 3840 × 2160 | 120 | 250 Mbps | Large-frame conformance test |

The encoder accepts even dimensions from 320 × 180 with at most 4096 samples on either axis and 8192 tiles of 32 × 32. The frame rate range is 24–240 FPS. Allowed budgets range from 10 to 300 Mbps, subject to the minimum below. Real-time throughput depends on hardware and scene complexity.

The minimum leaves room for consecutive independent pictures. For the native profile at 165 FPS, it is 82,987 kbps. This floor permits a valid stream but can leave very little detail in recovery frames. Clue reports the minimum before launch and preserves the requested settings.

## Wire format and rate control

The host advertises `ClueVbc2Version=2` with AV1 Main8 framing. The client opts in with `a=x-clue-vbc2:2`. VBF2 records use the existing whole-frame transport and negotiated encryption. A client requesting ordinary AV1 continues to receive AV1.

The 16-byte little-endian header contains the VBF2 magic, sequence number, picture kind and payload length, each a 32-bit word. The payload starts with four words carrying byte length, cutoff, high-magnitude count and intra word allowance. A directory follows in raster order, then each tile’s exact number of two-byte tokens.

* A motion entry uses one word for two signed 9-bit vectors in eighth-pixel units and a count capped at 1536.
* An independent entry contains six block means and a 16-bit count capped at 1536. Independent DCT pictures start a session and recover from cuts or loss.
* The sender strips alignment and offsets from GPU output. The receiver validates lengths and vectors, recreates the aligned directory, and rejects deltas after gaps until a new independent picture arrives. Both sides keep padded references. Only visible pixels are presented.

Each tick refills the budget by floor((kbps − 1500) × 125 / (fps + 1)) bytes. At most one tick of credit carries over. This bounds any sequence of FPS consecutive pictures, including refreshes. The model reserves 1.5 Mbps and charges whole 1384-byte data shards, 20% parity with a two-shard minimum, per-block rounding and 1534 bytes per transmitted shard. Retransmissions, different FEC settings and wall-clock bursts can change actual traffic.

## Verification on Windows

Build with the standard VBC2 toolchain. The profile check uses FFmpeg. For CPU Vulkan, point the Vulkan loader at a software driver and set `VBC_CPU_TEST=1`. Set `VBC_MOBILE=1` to request the receiver timeline path when supported.

```powershell
.\tools\build-vbc2.ps1
python tools\check_profiles.py
.\build\vbc2stream.exe 1920 1080 60 50000 input.nv12 decoded.nv12 30
```

The last argument sets a recovery interval in frames. Zero requests only the initial independent picture. The test reads visible NV12, pads the right and bottom edges, compares sender reconstruction with a separate decoder for every frame, checks rolling transport charges and writes only visible samples. At each forced recovery it first injects a broken sequence to test rejection. Use a fresh output path.

For a matched one-second motion benchmark, install NumPy and run `python tools/stream_quality.py --image source.png`. It uses the same source generator as the existing comparisons. FFmpeg measures full-frame luma PSNR and SSIM. The script samples every third row and column for chroma and dark-region metrics. Dark RMSE covers source luma codes 16–60. Temporal error measures the frame-to-frame difference of reconstruction errors at pixels that remain dark in both frames. Keep the same source hash and FFmpeg version when comparing runs.
