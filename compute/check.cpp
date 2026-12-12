// The same headless receiver is compiled for Windows x64 and Android arm64.
#include "codec.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

using namespace vbc2;
using Clock=std::chrono::steady_clock;

static uint64_t fingerprint(Engine& engine,std::vector<uint8_t>& plane,uint64_t hash){
    engine.download(plane);
    for(size_t i=0;i<plane.size();i+=8){
        uint64_t x;
        std::memcpy(&x,plane.data()+i,8);
        hash=(hash^x)*1099511628211ULL;
    }
    return hash;
}

int main(int argc,char** argv)try{
    if(argc<3||argc>4)throw std::invalid_argument("vbc2check CLIP SECONDS [expected_hex_digest]");
    int seconds=std::stoi(argv[2]);
    if(seconds<0||seconds>600)throw std::invalid_argument("Bad duration");
    std::ifstream in(argv[1],std::ios::binary);
    if(!in)throw std::runtime_error("Cannot open clip");
    std::vector<Record> frames;
    Record r;
    while(r.read(in,uint32_t(frames.size()))){
        if(frames.size()==256)throw std::runtime_error("Maximum 256 frames");
        frames.push_back(std::move(r));
    }
    Engine vk;
    vk.open(std::filesystem::absolute(argv[0]).parent_path()/"shaders",true);
    Decoder warm(vk);
    std::vector<uint8_t> plane(rawSize);
    uint64_t hash=14695981039346656037ULL;
    for(auto& frame:frames){
        warm.receive(frame.view());
        hash=fingerprint(vk,plane,hash);
    }
    std::cout<<"frames="<<frames.size()<<" digest="<<std::hex<<hash<<std::dec<<std::endl;
    if(argc==4&&hash!=std::stoull(argv[3],nullptr,16))
        throw std::runtime_error("Decoded pictures differ from PC");
    if(!seconds)return 0;
    std::vector<double> ticks;
    int late=0;
    ticks.reserve(seconds*vibe::fps);
    auto epoch=Clock::now();
    auto due=[&](size_t i){return epoch+std::chrono::nanoseconds(1000000000LL*i/vibe::fps);};
    while(ticks.size()<seconds*vibe::fps){
        Decoder decoder(vk);
        for(auto& frame:frames){
            std::this_thread::sleep_until(due(ticks.size()));
            auto start=Clock::now();
            decoder.receive(frame.view());
            auto end=Clock::now();
            ticks.push_back(std::chrono::duration<double,std::milli>(end-start).count());
            if(end>due(ticks.size()))++late;
            if(ticks.size()==seconds*vibe::fps)break;
        }
    }
    std::sort(ticks.begin(),ticks.end());
    auto p=[&](int n){return ticks[(n*ticks.size()+99)/100-1];};
    std::cout<<"ticks="<<ticks.size()<<" late="<<late<<" decode_ms p50="<<p(50)
             <<" p95="<<p(95)<<" p99="<<p(99)<<" max="<<ticks.back()<<std::endl;
    return 0;
}catch(const std::exception& e){
    std::cerr<<"Error: "<<e.what()<<"\n";
    return 1;
}
