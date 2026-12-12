#include "device.hpp"

namespace {
vibe::Profile profile(const std::string& name) {
    if (name == "baseline") return vibe::Profile::baseline;
    if (name == "detail") return vibe::Profile::detail;
    if (name == "vibe") return vibe::Profile::vibe;
    throw std::invalid_argument("Unknown profile");
}

int pipeEncode() {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout.exceptions(std::ios::badbit | std::ios::failbit);
    vibe::Settings s;
    GPU gpu;
    auto input = gpu.texture(s);
    vibe::Encoder encoder(input.Get(), s);
    vibe::Stream session;
    std::vector<uint8_t> raw(s.width * s.height * 3 / 2), prior(raw.size());
    bool first = true;
    while (std::cin.read(reinterpret_cast<char*>(raw.data()), raw.size())) {
        session.observeLuma(raw);
        auto result = session.submit(!first && raw == prior, [&](bool force, uint32_t rate) {
            gpu.context->UpdateSubresource(input.Get(), 0, nullptr, raw.data(), s.width, 0);
            return encoder.encode(force, rate);
        });
        auto h = result.record.header();
        std::cout.write(reinterpret_cast<const char*>(h.data()), h.size());
        auto data = result.record.payload;
        if (!data.empty()) std::cout.write(reinterpret_cast<const char*>(data.data()), data.size());
        std::cout.flush();
        first = false;
        raw.swap(prior);
    }
    if (first || std::cin.gcount() || !std::cin.eof()) throw std::runtime_error("Invalid NV12 input");
    return 0;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 2 && std::string(argv[1]) == "encode") return pipeEncode();
    bool live = argc == 6 && std::string(argv[5]) == "--live";
    if (argc != 5 && !live) {
        std::cerr << "Usage: vibecodec encode < in.nv12 > out.vbc\n"
                     "       vibecodec {baseline|vibe|detail} IN.nv12 OUT_PREFIX LOOPS [--live]\n";
        return 2;
    }
    vibe::Settings s;
    s.profile = profile(argv[1]);
    std::string prefix = argv[3];
    auto loops = std::stoi(argv[4]);
    if (loops < 1 || loops > 5000) throw std::runtime_error("Invalid loop count");
    GPU gpu;
    std::ifstream in(argv[2], std::ios::binary);
    if (!in) throw std::runtime_error("Input unavailable");
    std::vector<uint8_t> raw(s.width * s.height * 3 / 2);
    std::vector<Texture> corpus;
    std::vector<std::vector<uint8_t>> luma;
    std::vector<uint8_t> previous;
    while (in.read(reinterpret_cast<char*>(raw.data()), raw.size())) {
        if (corpus.size() >= 256) throw std::runtime_error("Maximum 256 resident frames");
        if (previous == raw) corpus.emplace_back(corpus.back());
        else corpus.emplace_back(gpu.texture(s, raw.data()));
        if (live) luma.emplace_back(raw.begin(), raw.begin() + s.width * s.height);
        previous.swap(raw);
        raw.resize(previous.size());
    }
    if (!in.eof() || in.gcount() || corpus.empty()) throw std::runtime_error("Invalid NV12 length");
    auto input = gpu.texture(s);
    std::ofstream out(prefix + ".hevc", std::ios::binary), csv(prefix + ".csv");
    out.exceptions(std::ios::badbit | std::ios::failbit);
    csv.exceptions(std::ios::badbit | std::ios::failbit);
    const bool custom = s.profile != vibe::Profile::baseline;
    std::ofstream stream(prefix + ".vbc", std::ios::binary);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    csv << "frame,us,bytes,qp,key,duplicate,hold,skipped,wire";
    if (live) csv << ",nvdec_us,total_us,start_lag_us,missed";
    csv << '\n';
    Pacer pacer;
    std::unique_ptr<vibe::Decoder> decoder;
    if (live) decoder = std::make_unique<vibe::Decoder>();
    // Warm clocks in a separate session. Never prime RC with future frames.
    {
        vibe::Encoder warm(input.Get(), s);
        for (int i = 0; i < 64; ++i) {
            gpu.context->CopyResource(input.Get(), corpus[i % corpus.size()].Get());
            auto frame = warm.encode();
            if (live) decoder->decode(frame.payload);
        }
    }
    vibe::Encoder encoder(input.Get(), s);
    uint32_t n = 0;
    vibe::Stream session;
    ID3D11Texture2D* last = nullptr;
    auto epoch = Clock::now();
    auto deadline = [&](uint32_t i) {
        return epoch + std::chrono::nanoseconds(1000000000LL * i / s.fps);
    };
    for (int loop = 0; loop < loops; ++loop) {
        for (const auto& source : corpus) {
            bool duplicate = last == source.Get();
            last = source.Get();
            auto encode = [&](bool force, uint32_t rate) {
                gpu.context->CopyResource(input.Get(), source.Get());
                return encoder.encode(force, rate);
            };
            if (live) pacer.wait(deadline(n));
            auto start = Clock::now();
            vibe::Submission result{};
            if (live && custom) session.observeLuma(luma[n % corpus.size()]);
            if (custom) result = session.submit(duplicate, encode);
            else {
                auto f = encode(n == 0, s.fps);
                result = {{n, f.key ? vibe::Kind::idr : vibe::Kind::predicted, f.payload}, f.qp, false};
            }
            const auto& r = result.record;
            auto h = r.header();
            auto size = uint32_t(r.payload.size()) + vibe::headerSize;
            auto encoded = Clock::now();
            if (live) decoder->decode(r.payload);
            auto end = Clock::now();
            using Micros = std::chrono::duration<double, std::micro>;
            auto us = Micros(encoded - start).count();
            if (loop == 0) {
                stream.write(reinterpret_cast<const char*>(h.data()), h.size());
                if (!r.payload.empty()) {
                    auto ptr = reinterpret_cast<const char*>(r.payload.data());
                    out.write(ptr, r.payload.size());
                    stream.write(ptr, r.payload.size());
                }
            }
            csv << n << ',' << us << ',' << size << ',' << result.qp << ','
                << (r.kind == vibe::Kind::idr) << ',' << duplicate << ','
                << (r.kind == vibe::Kind::hold) << ',' << result.skipped << ','
                << vibe::wireCost(size);
            if (live) {
                csv << ',' << Micros(end - encoded).count() << ',' << Micros(end - start).count()
                    << ',' << Micros(start - deadline(n)).count() << ',' << (end > deadline(n + 1));
            }
            csv << '\n';
            ++n;
        }
    }
    out.close();
    stream.close();
    csv.close();
    std::cout << n << " frames, " << corpus.size() << " saved\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Error: " << e.what() << '\n';
    return 1;
}
