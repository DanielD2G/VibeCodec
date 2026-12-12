// The same headless receiver is compiled for Windows x64 and Android arm64.
#include "codec.hpp"
#include "latency.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <numeric>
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
    if(argc<3||argc>4)throw std::invalid_argument("vbc2check CLIP SECONDS [expected_hex_digest|--trace]");
    const bool trace=argc==4 && std::string(argv[3])=="--trace";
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
#ifdef __ANDROID__
    DecodeThread thread;
#endif
    Decoder warm(vk);
    std::vector<uint8_t> plane(rawSize),expectedLast;
    const size_t count=seconds*vibe::fps;
    uint64_t hash=14695981039346656037ULL;
    for(auto& frame:frames){
        warm.receive(frame.view());
        if(trace)hash=14695981039346656037ULL;
        hash=fingerprint(vk,plane,hash);
        if(count && frame.header.index==(count-1)%frames.size())expectedLast=plane;
        if(trace){
            std::cout<<frame.header.index<<" "<<frame.header.kind<<" "<<std::hex<<hash<<std::dec<<"\n";
            if(const char* index=std::getenv("VBC_TRACE_FRAME"); index && frame.header.index==std::stoul(index)){
                std::ofstream out("vbc2-trace.nv12",std::ios::binary);
                if(!out.write(reinterpret_cast<const char*>(plane.data()),plane.size()))throw std::runtime_error("Trace output failed");
            }
        }
    }
    if(trace)return 0;
    std::cout<<"frames="<<frames.size()<<" digest="<<std::hex<<hash<<std::dec<<std::endl;
    if(argc==4&&hash!=std::stoull(argv[3],nullptr,16))
        throw std::runtime_error("Decoded pictures differ from PC");
    if(!seconds)return 0;
    std::vector<double> ticks;
    int late=0;
    std::vector<int64_t> ready;
    ready.reserve(seconds*vibe::fps);
    ticks.reserve(seconds*vibe::fps);
    auto epoch=Clock::now();
#ifdef __ANDROID__
    // Only wake the thread. No packet work before the scheduled time.
    constexpr auto lead=std::chrono::microseconds(400);
#else
    constexpr auto lead=std::chrono::microseconds(0);
#endif
    auto due=[&](size_t i){return epoch+std::chrono::nanoseconds(1000000000LL*i/vibe::fps);};
    while(ticks.size()<seconds*vibe::fps){
        Decoder decoder(vk);
        for(auto& frame:frames){
            auto target=due(ticks.size());
            std::this_thread::sleep_until(target-lead);
            while(Clock::now()<target){}
            auto start=Clock::now();
            decoder.receive(frame.view());
            auto end=Clock::now();
            ready.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(end-target).count());
            ticks.push_back(std::chrono::duration<double,std::milli>(end-start).count());
            if(end>due(ticks.size()))++late;
            if(ticks.size()==seconds*vibe::fps)break;
        }
    }
    // The warm-up downloads each picture. Verify the uninterrupted queue
    // too, with a full byte comparison after the very last timed fence.
    vk.download(plane);
    if(plane!=expectedLast)throw std::runtime_error("Timed decode differs from warm-up");
    std::cout<<"last_nv12=verified\n";
    if(const char* path=std::getenv("VBC_SAMPLES")){
        std::ofstream out(path);
        out.exceptions(std::ios::badbit|std::ios::failbit);
        out<<"tick,kind,service_ns,ready_ns\n";
        for(size_t i=0;i<ticks.size();i++){
            out<<i<<','<<frames[i%frames.size()].header.kind<<','<<uint64_t(ticks[i]*1e6+0.5)<<','<<ready[i]<<'\n';
        }
        out.close();
    }
    auto stats=[](std::vector<double>& values){
        std::sort(values.begin(),values.end());
        auto p=[&](int n){return values[(n*values.size()+99)/100-1];};
        std::cout<<" decode_ms p50="<<p(50)<<" p95="<<p(95)<<" p99="<<p(99)
                 <<" max="<<values.back()<<" mean="<<std::accumulate(values.begin(),values.end(),0.0)/values.size()
                 <<" sub_ms="<<(std::lower_bound(values.begin(),values.end(),1.0)-values.begin())
                 <<" over_period="<<(values.end()-std::upper_bound(values.begin(),values.end(),1000.0/vibe::fps))<<std::endl;
    };
    for(uint32_t k:{3,4,5}){
        std::vector<double> mode;
        for(size_t i=0;i<ticks.size();i++){
            auto& h=frames[i%frames.size()].header;
            if(h.kind==k)mode.push_back(ticks[i]);
        }
        if(!mode.empty()){
            std::cout<<"kind="<<k<<" count="<<mode.size();
            stats(mode);
        }
    }
    std::vector<double> elapsed;
    for(auto ns:ready)elapsed.push_back(ns/1e6);
    std::cout<<"ready_from_due";
    stats(elapsed);
    std::cout<<"ticks="<<ticks.size()<<" late="<<late;
    stats(ticks);
    return 0;
}catch(const std::exception& e){
    std::cerr<<"Error: "<<e.what()<<"\n";
    return 1;
}
