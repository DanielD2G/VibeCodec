#pragma once
#include "codec.hpp"
#include <chrono>

namespace cast {
using namespace vbc2;
using Clock=std::chrono::steady_clock;
inline int64_t now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();}
constexpr uint32_t profile=0x324c4343; // CCL2, little endian
constexpr int probes=40;
constexpr int maxSeconds=300;
struct Hello {
    uint32_t version, width, height, fps, count;
    char ticket[32];
};
struct Ack {
    int64_t frame,received,decoded,submitted,completed;
};
struct Probe {int64_t sent,received,reply;};
static_assert(sizeof(Hello)==52 && sizeof(Ack)==40 && sizeof(Probe)==24);
inline uint64_t digest(Data frame){
    uint64_t v=14695981039346656037ULL;
    for(size_t i=0;i<frame.size();i+=8){
        uint64_t x;
        std::memcpy(&x,frame.data()+i,8);
        v=(v^x)*1099511628211ULL;
    }
    return v;
}
}
