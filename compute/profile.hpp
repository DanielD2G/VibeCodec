#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include "vbc.hpp"

namespace vbc2 {
// Visible samples and reference storage are different when the right or bottom
// edge is partial. The encoder replicates the nearest source texel into padding.
struct Profile {
    uint32_t width=3040, height=1904, fps=165, kbps=300000;
    uint32_t stride=3040, rows=1904, tiles=5700;
    uint32_t maxWords=28500, packetLimit=360000;
    bool flexible=false;

    uint32_t area() const {return stride*rows;}
    uint32_t rawSize() const {return area()*3/2;}
    uint32_t prefix() const {return 4+2*tiles;}
    uint32_t intraPrefix() const {return 4+3*tiles;}
    uint32_t palettePrefix() const {return 4+tiles;}
    uint32_t capacity() const {return 4*(prefix()+maxWords);}
    // Each of the old GPU directories rounds the per-tile count up to a
    // word. The transport strips this padding and carries exact token counts.
    uint32_t gpuIntraBytes(uint32_t allowance) const {
        uint32_t tokens=(allowance-16-8*tiles)/2;
        return 4*(intraPrefix()+std::min(131071u,(tokens+tiles)/2));
    }
    uint32_t wirePerFrame() const {return (kbps-1500)*125/(fps+1);}
    static uint32_t bytesFor(uint32_t wire){
        uint32_t lo=0,hi=360000/4;
        while(lo<hi){
            auto mid=(lo+hi+1)/2;
            if(vibe::wireCost(mid*4+16)<=wire)lo=mid;
            else hi=mid-1;
        }
        return lo*4;
    }
    static Profile make(uint32_t w,uint32_t h,uint32_t hz,uint32_t rate){
        if(w<320||h<180||w>4096||h>4096||((w|h)&1)||hz<24||hz>240||
           rate<10000||rate>300000)throw std::invalid_argument("Unsupported VBC2 SDR profile");
        Profile p;
        p.width=w;p.height=h;p.fps=hz;p.kbps=rate;p.flexible=true;
        p.stride=(w+31)&~31u;
        p.rows=(h+15)&~15u;
        p.tiles=(p.stride/32)*((p.rows+31)/32);
        if(p.tiles>8192)throw std::invalid_argument("VBC2 tile limit");
        p.packetLimit=bytesFor(p.wirePerFrame());
        // Always leave room for an independent picture, even on two
        // consecutive refresh requests. No unbudgeted recovery frames.
        if(p.packetLimit<16+8*p.tiles+4)
            throw std::invalid_argument("VBC2 bitrate too low for resolution and frame rate");
        uint32_t tokens=(p.packetLimit-16-4*p.tiles)/2;
        p.maxWords=std::min(65535u,(tokens+p.tiles)/2);
        return p;
    }
};
} // namespace vbc2
