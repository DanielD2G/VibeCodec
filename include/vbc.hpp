#pragma once

#include "vibe.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>

namespace vibe {
// VBC1 is a fixed display profile. A record describes exactly one 165 Hz tick.
// Integers on the wire are unsigned, little endian, independent of ABI padding.
constexpr uint32_t fps = 165;
constexpr uint32_t headerSize = 16;
constexpr uint32_t videoBytes = 238988000 / 8;
constexpr uint32_t wireBytes = (300000000 - 1500000) / 8;
constexpr uint32_t maxPayload = 2 * (videoBytes / fps) - headerSize;
enum class Kind : uint32_t { idr, predicted, hold };

struct Record {
    uint32_t seq;
    Kind kind;
    Bytes payload;
    std::array<uint8_t, headerSize> header() const {
        std::array<uint8_t, headerSize> h{'V','B','C','1'};
        auto put = [&](int off, uint32_t n) {
            for (int i = 0; i < 4; ++i) h[off + i] = uint8_t(n >> (8 * i));
        };
        put(4, seq);
        put(8, uint32_t(kind));
        put(12, uint32_t(payload.size()));
        return h;
    }
};

// Model the configured Clue link conservatively, accounting for final shard
// padding, ceil(20% FEC), two parity shards minimum and per-block rounding.
constexpr uint32_t wireCost(uint32_t bytes) {
    uint32_t data = (bytes + 8 + 1383) / 1384;
    uint32_t blocks = (data + 199) / 200;
    return 1534 * (data + std::max(2u, (data + 4) / 5) + (blocks - 1));
}

// Rolling one-second limits, plus a short reservoir to constrain bursts.
// Reserve a HOLD in every slot, including future slots. No pacing queue.
class Budget {
    struct Cost { uint32_t video, wire; };
    static constexpr Cost hold{headerSize, wireCost(headerSize)};
    std::array<Cost, fps> history{};
    uint32_t next{};
    Cost sum{fps * hold.video, fps * hold.wire};
    uint32_t credit = 2 * (videoBytes / fps);
public:
    Budget() { history.fill(hold); }
    bool accept(size_t payload) {
        if (payload > maxPayload) return false;
        uint32_t n = uint32_t(payload) + headerSize;
        Cost c{n, wireCost(n)}, old = history[next];
        Cost total{sum.video - old.video + c.video, sum.wire - old.wire + c.wire};
        if (total.video > videoBytes || total.wire > wireBytes || n > credit)
            return false;
        history[next] = c;
        next = (next + 1) % fps;
        sum = total;
        credit = std::min(2 * (videoBytes / fps), credit - n + videoBytes / fps);
        return true;
    }
};

struct Submission {
    Record record;
    uint32_t qp;
    bool skipped; // true only on overload, not for a source-confirmed duplicate
};

// The caller owns the NV12 texture. A duplicate means identical to the last
// submitted image, including the cursor. Never infer identity from a hash.
class Stream {
    Budget budget;
    uint32_t seq{};
    bool needKey = true;
    bool haveImage = false;
    uint16_t repeats{};
    uint32_t lastQP = 51;
    std::array<uint8_t, 512> prior{};
    bool sampled = false;
public:
    void requestIDR() { needKey = true; }

    // Optional when luma is already CPU-visible. A hard cut after a very
    // finely quantized P frame is most likely to overflow the burst limit.
    // A false positive can only request an IDR, never drop a changed frame.
    void observeLuma(Bytes y, size_t pitch = 3040) {
        if (pitch < 3040 || y.size() / pitch < 1904)
            throw std::invalid_argument("Invalid luma plane");
        uint32_t distance = 0;
        for (size_t row = 0; row < 16; ++row) {
            auto* p = y.data() + (row * 119 + 59) * pitch;
            for (size_t col = 0; col < 32; ++col) {
                auto& last = prior[row * 32 + col];
                uint8_t value = p[col * 95 + 47];
                distance += value > last ? value - last : last - value;
                last = value;
            }
        }
        if (sampled && lastQP <= 8 && distance > 40 * prior.size()) requestIDR();
        sampled = true;
    }

    template<class Encode>
    Submission submit(bool duplicate, Encode&& encode) {
        repeats = uint16_t((repeats << 1) | (duplicate && !needKey));
        // A sustained slower render rate leaves a larger budget per fresh
        // image. The display clock and rolling byte ceilings never change.
        const uint32_t rate = std::popcount(repeats) >= 2 ? 140 : fps;
        if (!duplicate || needKey) {
            Frame f = encode(needKey, rate);
            if (f.payload.empty() || (needKey && !f.key))
                throw std::runtime_error("Invalid encoder output");
            // A hard scene change can defeat the inter rate estimate. Try
            // the same input once as a self-contained picture, never enqueue.
            if (f.payload.size() > maxPayload) {
                f = encode(true, rate);
                if (!f.key || f.payload.empty()) throw std::runtime_error("Missing recovery IDR");
            }
            if (budget.accept(f.payload.size())) {
                haveImage = true;
                needKey = false;
                lastQP = f.qp;
                return {{seq++, f.key ? Kind::idr : Kind::predicted, f.payload}, f.qp, false};
            }
            // No future P may reference the suppressed picture.
            needKey = true;
            if (!haveImage) throw std::runtime_error("First IDR exceeds burst budget");
        }
        if (!budget.accept(0)) throw std::logic_error("Missing HOLD reserve");
        return {{seq++, Kind::hold, {}}, 0, needKey};
    }
};
} // namespace vibe
