# Clue video sender

Build `vbc2cast.exe` with `tools/build-vbc2.ps1`. The matching Clue checkout has the opt-in VBC2 activity and an ADB test harness in `ClueClient/tools/measure-vbc2.ps1`. Start the harness from Clue. The activity and the host process close when the requested number of frames has been drawn.

* `-Source path.nv12` repeats a short raw reference sequence. The RTX encodes every picture. Use test data on a trusted network. The TCP measurement channel has no encryption.
* `-Desktop` mirrors the primary landscape desktop via an ADB forward on loopback. DXGI duplication feeds a D3D11 conversion shader and a bounded readback into the Vulkan upload slot. This is a separate capture path from the resident reference test. A stationary desktop may have fewer new source images than draws.
* CCL2 is a fixed little-endian diagnostic stream. The sender supplies a launch ticket and profile, waits for the receiver to acknowledge the capability and exchanges 40 clock probes. It then sends exactly the negotiated number of VBC2 headers and payloads. The receiver responds with a frame number and four device timestamps after each GL fence. Two outstanding records limit backpressure. The final round of clock probes precedes a comparison of the last reconstructed NV12 picture.
* Android `openFront` borrows two distinct GPU data buffers for planar I420. After a successful decode, `planarIndex()` identifies the buffer the caller may read. Complete that read before the next receive or download. Keep both allocations alive through engine destruction. `download()` returns compact NV12. The original `outputNV12()` is for the normal NV12 engine only.
* The standalone sender has no audio or input channel. It changes neither the installed streaming host nor its protocol.
