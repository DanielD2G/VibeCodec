#pragma once
#include "codec.hpp"
#include <vector>

namespace vbc2 {
// Negotiated version 3. The fixed benchmark file format stays readable via
// Encoder/Decoder. This path has its own magic so profiles cannot be confused.
constexpr uint32_t flexMagic=0x33464256u; // VBF3
constexpr size_t expandedCapacity=416*1024;

inline uint32_t load32(const uint8_t* p){
    uint32_t v;
    std::memcpy(&v,p,4);
    return v;
}
inline void store32(uint8_t* p,uint32_t v){std::memcpy(p,&v,4);}

// GPU workgroups emit word-aligned tiles in completion order. Serialize in
// raster order instead: no offsets, no per-tile alignment, exact token count.
// Motion entries carry two signed 10-bit components, an 11-bit token count
// and a shared scale bit. Small vectors retain eighth-pixel accuracy.
// The search rounds larger vectors to half pixels before reconstruction.
// Intra entries carry six DC bytes and a 16-bit count.
inline Data compact(const Profile& p,Data gpu,bool intra,std::span<uint8_t> out){
    uint32_t stride=intra?8:4;
    size_t end=16+stride*p.tiles;
    if(out.size()<end)throw std::runtime_error("Compact directory");
    uint32_t shift=intra?17:16;
    auto body=(intra?p.intraPrefix():p.prefix())*4;
    if(gpu.size()<body)throw std::runtime_error("Truncated encoder output");
    std::memcpy(out.data(),gpu.data(),16);
    for(unsigned i=0;i<p.tiles;++i){
        auto src=gpu.data()+16+i*(stride+4);
        auto dst=out.data()+16+i*stride;
        auto desc=load32(src+stride);
        unsigned count=desc>>shift;
        size_t pos=body+4*(desc&((1u<<shift)-1));
        if(count>1536||pos+2*count>gpu.size()||end+2*count>out.size())
            throw std::runtime_error("Compressed tile exceeds budget");
        if(intra){
            std::memcpy(dst,src,6);
            dst[6]=uint8_t(count);
            dst[7]=uint8_t(count>>8);
        }else{
            auto mv=load32(src);
            int x=int16_t(mv),y=int16_t(mv>>16);
            const auto span=std::max(std::abs(x),std::abs(y));
            if(span>maxPairedMotion)throw std::runtime_error("Motion exceeds reference range");
            bool coarse=span>511;
            if(coarse){
                if((x|y)&3)throw std::runtime_error("Unrepresentable motion");
                x/=4;y/=4;
            }
            store32(dst,(uint32_t(x)&1023u)|((uint32_t(y)&1023u)<<10)|(count<<20)|(uint32_t(coarse)<<31));
        }
        std::memcpy(out.data()+end,gpu.data()+pos,2*count);
        end+=2*count;
    }
    store32(out.data(),uint32_t(end));
    return {out.data(),end};
}

inline Data expand(const Profile& p,Data input,bool intra,std::span<uint8_t> output){
    unsigned stride=intra?8:4;
    size_t pos=16+stride*p.tiles;
    size_t base=(intra?p.intraPrefix():p.prefix())*4;
    if(input.size()<pos||input.size()>intraCapacity||input.size()!=load32(input.data())||
       output.size()<base)throw std::runtime_error("Invalid VBF3 size");
    std::memcpy(output.data(),input.data(),16);
    uint32_t words=0,limit=intra?131071:p.maxWords;
    for(unsigned i=0;i<p.tiles;++i){
        auto src=input.data()+16+i*stride;
        auto dst=output.data()+16+i*(stride+4);
        unsigned count;
        if(intra){
            std::memcpy(dst,src,6);
            dst[6]=dst[7]=0;
            count=src[6]|(unsigned(src[7])<<8);
        }else{
            auto v=load32(src);
            int scale=(v>>31)?4:1;
            int x=(int(v<<22)>>22)*scale,y=(int(v<<12)>>22)*scale;
            if(std::abs(x)>maxPairedMotion||std::abs(y)>maxPairedMotion)throw std::runtime_error("VBF3 vector");
            store32(dst,(uint32_t(x)&65535u)|(uint32_t(y)<<16));
            count=(v>>20)&2047u;
        }
        auto next=words+(count+1)/2;
        if(count>1536||pos+count*2>input.size()||next>limit||base+4*next>output.size())
            throw std::runtime_error("VBF3 tile bounds");
        store32(dst+stride,words|(count<<(intra?17:16)));
        std::memcpy(output.data()+base+4*words,input.data()+pos,count*2);
        if(count&1)std::memset(output.data()+base+4*next-2,0,2);
        words=next;
        pos+=count*2;
    }
    if(pos!=input.size())throw std::runtime_error("Trailing VBF3 bytes");
    store32(output.data(),words);
    return {output.data(),base+4*words};
}

// One tick of burst credit. Any fps consecutive charges are bounded by
// (fps+1)*refill, including parity, padding and the reserved audio bandwidth.
class LinkBudget {
    uint32_t refill,credit;
public:
    explicit LinkBudget(const Profile& p):refill(p.wirePerFrame()),credit(refill){}
    uint32_t available() const {return Profile::bytesFor(credit+refill);}
    void charge(size_t payload){
        if(payload>intraCapacity)throw std::runtime_error("VBF3 oversize");
        auto cost=vibe::wireCost(uint32_t(payload)+16);
        if(cost>credit+refill)throw std::runtime_error("VBF3 link budget");
        credit=std::min(refill,credit+refill-cost);
    }
};

class StreamEncoder {
    Engine& vk;
    const Profile& p;
    LinkBudget rate;
    std::vector<uint8_t> wire=std::vector<uint8_t>(intraCapacity);
    uint32_t sequence=0;
public:
    explicit StreamEncoder(Engine& e):vk(e),p(e.config()),rate(p){
        if(!p.flexible)throw std::invalid_argument("Missing VBF3 profile");
    }
    Frame encode(Buffer input,bool refresh=false){
        bool intra=refresh||sequence==0;
        uint32_t limit=intra?rate.available():p.packetLimit;
        auto expanded=vk.encode(input,intra?p.gpuIntraBytes(limit):0);
        // On a cut, avoid predicting a new scene from unrelated pixels.
        // Reconstruct the same independent picture on both peers.
        if(!intra && load32(expanded.data()+8)>35000u*p.tiles/5700u){
            intra=true;
            limit=rate.available();
            expanded=vk.encode(input,p.gpuIntraBytes(limit));
        }
        auto data=compact(p,expanded,intra,{wire.data(),limit});
        rate.charge(data.size());
        return {{flexMagic,sequence++,intra?Intra:Motion,uint32_t(data.size())},data};
    }
};
class StreamDecoder {
    Engine& vk;
    const Profile& p;
    std::vector<uint8_t> gpu=std::vector<uint8_t>(expandedCapacity);
    LinkBudget rate;
    uint32_t expected=0;
    bool valid=false;
public:
    explicit StreamDecoder(Engine& e):vk(e),p(e.config()),rate(p){}
    void receive(const Frame& f){
        auto& h=f.header;
        bool intra=h.kind==Intra;
        bool continuous=valid&&h.index==expected;
        valid=false;
        if(!p.flexible||h.version!=flexMagic||h.bytes!=f.payload.size()||
           (!intra&&(h.kind!=Motion||!continuous||h.bytes>p.packetLimit)))
            throw std::runtime_error("VBF3 profile or reference mismatch");
        if(!continuous)rate=LinkBudget(p);
        rate.charge(h.bytes);
        auto data=expand(p,f.payload,intra,gpu);
        vk.decode(data,false,intra);
        valid=true;
        expected=h.index+1;
    }
};
} // namespace vbc2
