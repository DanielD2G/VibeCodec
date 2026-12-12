#pragma once
#include <cstdint>
#include <memory>
#include <span>

struct ID3D11Texture2D;

namespace vibe {
using Bytes = std::span<const uint8_t>;
enum class Profile { baseline, detail, vibe };
struct Settings {
    uint32_t width = 3040, height = 1904, fps = 165;
    uint32_t videoKbps = 238988;
    Profile profile = Profile::vibe;
};
struct Frame {
    Bytes payload;
    uint32_t qp;
    bool key;
};

// One NV12 texture, registered once. Keep its device alive and serialize D3D calls.
// The returned bytes remain valid until the next encode or destruction.
class Encoder {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Encoder(ID3D11Texture2D* input, Settings settings);
    ~Encoder();
    Frame encode(bool forceIDR = false, uint32_t renderFps = 0);
};

struct Surface {
    uint64_t devicePtr;
    uint32_t pitch;
};
// Owns a CUDA context on the calling thread. Feed one validated VBC1 payload
// per tick. The NV12 device pointer survives HOLD and expires at the next AU.
class Decoder {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Decoder();
    ~Decoder();
    Surface decode(Bytes au);
};
} // namespace vibe
