#include "vbc.hpp"
#include <deque>
#include <iostream>
#include <random>
#include <vector>

namespace {
using namespace vibe;
void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void budgetTest() {
    Budget b;
    require(wireCost(headerSize) == 3 * 1534, "Minimum parity");
    require(wireCost(1384 * 5 - 8) == 7 * 1534, "Exact packet boundary");
    require(wireCost(1384 * 5 - 7) == 8 * 1534, "Partial packet padding");
    require(!b.accept(maxPayload + 1), "Reject oversize");
    require(b.accept(maxPayload), "First burst");
    require(!b.accept(maxPayload), "Consecutive bursts");
    require(b.accept(0), "HOLD after burst");
    require(!b.accept(maxPayload), "HOLD metadata costs credit");
    require(b.accept(maxPayload - headerSize), "Credit recovery");
    Budget randomBudget;
    std::mt19937 rng(5080);
    std::deque<uint32_t> history;
    uint64_t total = 0, wire = 0;
    int denied = 0;
    for (int i = 0; i < 200000; ++i) {
        uint32_t bytes = rng() % (maxPayload + 80000);
        if (!randomBudget.accept(bytes)) {
            require(randomBudget.accept(0), "No slot for HOLD");
            bytes = 0;
            ++denied;
        }
        bytes += headerSize;
        history.push_back(bytes);
        total += bytes;
        wire += wireCost(bytes);
        if (history.size() > fps) {
            total -= history.front();
            wire -= wireCost(history.front());
            history.pop_front();
        }
        require(total <= videoBytes && wire <= wireBytes, "One-second ceiling");
    }
    require(denied > 0 && denied < 150000, "Governor must pass useful traffic");
}

void streamTest() {
    Stream stream;
    std::vector<uint8_t> frame(maxPayload + 1);
    int calls = 0;
    auto good = [&](bool key, uint32_t) -> Frame {
        ++calls;
        return {Bytes(frame).first(123), 21, key};
    };
    auto first = stream.submit(true, good);
    require(first.record.seq == 0 && first.record.kind == Kind::idr, "Initial IDR");
    auto hold = stream.submit(true, good);
    require(calls == 1 && hold.record.kind == Kind::hold && !hold.skipped, "Duplicate bypass");
    std::array<uint8_t,16> expected{'V','B','C','1',1,0,0,0,2,0,0,0,0,0,0,0};
    require(hold.record.header() == expected, "Header layout");
    auto p = stream.submit(false, [&](bool key, uint32_t rate) {
        require(rate == 165 && !key, "Nominal frame rate");
        return good(key, rate);
    });
    require(p.record.kind == Kind::predicted && p.record.header()[12] == 123, "P record");
    stream.submit(true, good);
    auto recovered = stream.submit(false, [&](bool key, uint32_t rate) -> Frame {
        require(rate < fps, "Give credit for repeats");
        return key ? good(true, rate) : Frame{frame, 22, false};
    });
    require(recovered.record.kind == Kind::idr && !recovered.skipped, "Retry on cut");
    int attempts = 0;
    auto dropped = stream.submit(false, [&](bool key, uint32_t) -> Frame {
        ++attempts;
        return {frame, 22, key};
    });
    require(attempts == 2 && dropped.record.kind == Kind::hold && dropped.skipped,
            "Bound overload work");
    require(stream.submit(true, good).record.kind == Kind::idr, "Repair broken P chain");
    stream.requestIDR();
    require(stream.submit(true, good).record.kind == Kind::idr, "External loss report");
    Stream empty;
    bool threw = false;
    try {
        empty.submit(false, [&](bool, uint32_t) -> Frame { return {frame, 32, true}; });
    } catch (const std::runtime_error&) { threw = true; }
    require(threw, "Cannot start with HOLD");
    Stream scene;
    std::vector<uint8_t> y(3040 * 1904, 16);
    auto lowQP = [&](bool key, uint32_t) -> Frame { return {Bytes(frame).first(500), 4, key}; };
    scene.observeLuma(y);
    scene.submit(false, lowQP);
    scene.observeLuma(y);
    require(scene.submit(false, lowQP).record.kind == Kind::predicted, "No spurious cut");
    std::fill(y.begin(), y.end(), 180);
    scene.observeLuma(y);
    require(scene.submit(false, lowQP).record.kind == Kind::idr, "Protect scene cut");
}
} // namespace

int main() try {
    budgetTest();
    streamTest();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
