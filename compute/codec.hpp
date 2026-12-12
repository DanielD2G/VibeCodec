#pragma once
#include "engine.hpp"
#include "vbc.hpp"
#include <cstring>
#include <istream>

namespace vbc2 {
constexpr uint32_t magic=0x32434256u;
enum Kind : uint32_t { Motion=3, Palette=4, Intra=5 };
struct Header { uint32_t version,index,kind,bytes; };
static_assert(sizeof(Header)==vibe::headerSize && std::endian::native==std::endian::little);

struct Frame {
    Header header;
    Data payload;
    uint32_t cutoff{},high{};
};

// Charge complete shards. A full reservoir plus 165 refills stays within the
// link budget. Even the minimum allowance can hold a full motion frame.
class Rate {
    static constexpr uint32_t refill=146, reserve=170, shard=1534;
    static_assert((refill*vibe::fps+reserve)*shard<=vibe::wireBytes);
    static_assert(vibe::wireCost(capacity+16)<=refill*shard);
    uint32_t credit=reserve;
    vibe::Budget verify;
public:
    uint32_t available() const {
        uint32_t lo=capacity/4,hi=intraCapacity/4;
        while(lo<hi){
            uint32_t mid=(lo+hi+1)/2;
            if(vibe::wireCost(mid*4+16)<=(credit+refill)*shard)lo=mid;
            else hi=mid-1;
        }
        return lo*4;
    }
    void charge(uint32_t bytes){
        uint32_t cost=vibe::wireCost(bytes+16)/shard;
        if(cost>credit+refill||!verify.accept(bytes))throw std::runtime_error("VBC2 budget violation");
        credit=std::min(reserve,credit+refill-cost);
    }
};

class Encoder {
    Engine& vk;
    Rate rate;
    uint32_t seq{};
    bool preferPalette{};
public:
    explicit Encoder(Engine& e):vk(e){}
    // Returns a view valid until the next encode call. Force a self-contained
    // image at startup, on receiver feedback or after losing a reference.
    Frame encode(Buffer input,bool force=false){
        force|=seq==0;
        uint32_t kind=Motion,cutoff=0,high=0;
        uint32_t allowance=rate.available();
        Data data;
        if(force||preferPalette){
            data=vk.palette(input);
            if(!data.empty())kind=Palette;
        }
        if(kind!=Palette&&!force){
            data=vk.encode(input);
            std::memcpy(&cutoff,data.data()+4,4);
            std::memcpy(&high,data.data()+8,4);
        }
        if(high>35000 && !preferPalette){
            data=vk.palette(input);
            if(!data.empty())kind=Palette;
        }
        if((kind!=Palette && (force||high>35000))||data.size()>allowance){
            kind=Intra;
            data=vk.encode(input,allowance);
        }
        rate.charge(uint32_t(data.size()));
        preferPalette=kind==Palette;
        return {{magic,seq++,kind,uint32_t(data.size())},data,cutoff,high};
    }
};

inline void checkHeader(const Header& h,uint32_t expected){
    if(h.version!=magic || h.index!=expected || h.bytes>intraCapacity ||
       h.kind<Motion || h.kind>Intra || (h.kind==Motion && !expected))
        throw std::runtime_error("Invalid VBC2 record or broken reference chain");
}

class Decoder {
    Engine& vk;
    uint32_t next{};
    vibe::Budget budget;
public:
    explicit Decoder(Engine& e):vk(e){}
    void receive(const Frame& frame){
        auto& h=frame.header;
        checkHeader(h,next);
        if(h.bytes!=frame.payload.size()||!budget.accept(h.bytes))
            throw std::runtime_error("Invalid VBC2 packet size or rate");
        vk.decode(frame.payload,h.kind==Palette,h.kind==Intra);
        ++next;
    }
};

struct Record {
    Header header;
    std::vector<uint8_t> payload;
    Frame view() const { return {header,payload}; }
    bool read(std::istream& in,uint32_t seq){
        if(!in.read(reinterpret_cast<char*>(&header),sizeof header)){
            if(!seq||in.gcount()||!in.eof())throw std::runtime_error("Incomplete VBC2 file");
            return false;
        }
        checkHeader(header,seq);
        payload.resize(header.bytes);
        if(!in.read(reinterpret_cast<char*>(payload.data()),header.bytes))
            throw std::runtime_error("Truncated VBC2 record");
        return true;
    }
};
} // namespace vbc2
