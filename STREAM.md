# VBC2 paired streaming

The Clue client and host negotiate version 3 for each connection. Update both peers and the Windows adapter together. Versions 1 and 2 use incompatible motion records. Existing standalone VBC2 files and the TCP benchmark retain their original format.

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

The host advertises `ClueVbc2Version=3` with AV1 Main8 framing. The client opts in with `a=x-clue-vbc2:3`. VBF3 records use the existing whole-frame transport and negotiated encryption. A client requesting ordinary AV1 continues to receive AV1.

The 16-byte little-endian header contains the VBF3 magic, sequence number, picture kind and payload length, each a 32-bit word. The payload starts with four words carrying byte length, cutoff, high-magnitude count and intra word allowance. A directory follows in raster order, then each tile’s exact number of two-byte tokens.

* A motion entry uses one word. Bits 0–9 and 10–19 hold signed horizontal and vertical components. Bits 20–30 hold the token count, capped at 1536. Bit 31 selects half-pixel units when set and eighth-pixel units otherwise. If either magnitude exceeds 511 eighths, both components are rounded before prediction. Decoders reject displacement beyond 128 pixels on either axis.
* An independent entry contains six block means and a 16-bit count capped at 1536. Independent DCT pictures start a session and recover from cuts or loss.
* The sender strips alignment and offsets from GPU output. The receiver validates lengths and vectors, recreates the aligned directory, and rejects deltas after gaps until a new independent picture arrives. Both sides keep padded references. Only visible pixels are presented.

Each tick refills the budget by floor((kbps − 1500) × 125 / (fps + 1)) bytes. At most one tick of credit carries over. This bounds any sequence of FPS consecutive pictures, including refreshes. The model reserves 1.5 Mbps and charges whole 1384-byte data shards, 20% parity with a two-shard minimum, per-block rounding and 1534 bytes per transmitted shard. Retransmissions, different FEC settings and wall-clock bursts can change actual traffic.

## Motion search

A sparse first pass interleaves 16- and 24-pixel steps across tiles. The next passes use 4, 1 and 0.25 pixels. Refinement tests adjacent tiles, stationary content and the previous motion of the current tile. The encoder keeps exact whole-pixel matches on fast translations to reduce repeated filtering of edges. An independent picture clears the per-tile motion history. The decoder needs only the transmitted vector and the last reconstructed picture.

## Verification on Windows

Build with the standard VBC2 toolchain. The profile check uses FFmpeg. For CPU Vulkan, point the Vulkan loader at a software driver and set `VBC_CPU_TEST=1`. Set `VBC_MOBILE=1` to request the receiver timeline path when supported.

```powershell
.\tools\build-vbc2.ps1
python tools\check_profiles.py
.\build\vbc2stream.exe 1920 1080 60 50000 input.nv12 decoded.nv12 30
```

The last argument sets a recovery interval in frames. Zero requests only the initial independent picture. The test reads visible NV12, pads the right and bottom edges, compares sender reconstruction with a separate decoder for every frame, checks rolling transport charges and writes only visible samples. At each forced recovery it first injects a broken sequence to test rejection. Use a fresh output path.

For a matched one-second motion benchmark, install NumPy and run `python tools/stream_quality.py --image source.png`. It uses the same source generator as the existing comparisons. FFmpeg measures full-frame luma PSNR and SSIM. The script samples every third row and column for chroma and dark-region metrics. Dark RMSE covers source luma codes 16–60. Temporal error measures the frame-to-frame difference of reconstruction errors at pixels that remain dark in both frames. Keep the same source hash and FFmpeg version when comparing runs.

### Rapid movement and stationary overlays

Run `python tools/motion_quality.py --image source.png`. Add `--reference-build path/to/old/build` to compare two builds on exactly the same NV12 input. Each build needs `vbc2stream.exe` and its own `shaders` directory. Repeat with `--native` for the panel profile.

The default stress test uses eight 32-frame sequences at 960 × 544, 60 FPS and 18 Mbps. A fixed high-contrast overlay sits over a stationary crop, translations in both directions, diagonal pans and a scene cut. The native run uses a 36 × 6 pixel displacement per frame at 3040 × 1904, 165 FPS and 300 Mbps. Both modes start every sequence with an independent picture. Compare the luma, chroma and overlay PSNR values and dark RMSE. Each run also checks exact reconstruction and the rolling byte budget. The native clip lasts less than one second, so its peak byte count covers only those 32 frames. GPU scheduling can change which equal-priority coefficients receive the final tokens. Small score differences between runs are expected.
