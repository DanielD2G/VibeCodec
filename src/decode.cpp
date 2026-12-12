#include "vbc.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <vector>

namespace {
std::vector<vibe::Bytes> parse(vibe::Bytes stream) {
    std::vector<vibe::Bytes> frames;
    while (!stream.empty()) {
        auto read = [&](int offset) {
            uint32_t n{};
            for (int i = 0; i < 4; ++i) n |= uint32_t(stream[offset + i]) << (8 * i);
            return n;
        };
        if (stream.size() < 16 || read(0) != 0x31434256 || read(4) != frames.size())
            throw std::runtime_error("Bad VBC1 header");
        uint32_t kind = read(8), size = read(12);
        if (kind > 2 || (frames.empty() && kind) || size > 2097152 ||
            (kind == 2) != (size == 0) || size > stream.size() - 16)
            throw std::runtime_error("Invalid VBC1 record");
        frames.push_back(stream.subspan(16, size));
        stream = stream.subspan(16 + size);
    }
    return frames;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 4) throw std::runtime_error("Usage: vibedecode IN.vbc OUT.csv LOOPS");
    std::ifstream in(argv[1], std::ios::binary | std::ios::ate);
    std::streamoff size = in.tellg();
    int loops = std::stoi(argv[3]);
    if (size <= 0 || size > 96 * 1024 * 1024 || loops < 1 || loops > 5000)
        throw std::runtime_error("Invalid benchmark arguments");
    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    if (!in.seekg(0).read(reinterpret_cast<char*>(buffer.data()), size))
        throw std::runtime_error("Short read");
    auto frames = parse(buffer);
    vibe::Decoder d;

    std::ofstream out(argv[2]);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "frame,us,hold\n";
    using Clock = std::chrono::steady_clock;
    size_t n = 0;
    for (int loop = -1; loop < loops; ++loop) {
        for (auto frame : frames) {
            auto t = Clock::now();
            d.decode(frame);
            double us = std::chrono::duration<double, std::micro>(Clock::now() - t).count();
            if (loop >= 0) out << n++ << ',' << us << ',' << frame.empty() << '\n';
        }
    }
    out.close();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
