#include "stream.hpp"
#include <deque>
#include <iostream>
#include <random>

using namespace vbc2;
namespace {
void check(bool ok){
    if(!ok)throw std::runtime_error("Transport invariant");
}
template<class F> void rejects(F f){
    try{ f(); }
    catch(const std::invalid_argument&){return;}
    catch(const std::runtime_error&){return;}
    throw std::runtime_error("Unexpected success");
}

void roundTrip(bool intra){
    auto p=Profile::make(638,358,60,20000);
    auto base=4*(intra?p.intraPrefix():p.prefix());
    std::vector<uint8_t> src(base),packet(intraCapacity),back(expandedCapacity);
    uint32_t words=0;
    for(uint32_t i=0;i<p.tiles;i++){
        auto d=src.data()+16+i*(intra?12:8);
        uint32_t n=i%7;
        if(i==0)n=1536;
        if(intra){
            for(unsigned j=0;j<6;j++)d[j]=uint8_t(251+i+j);
        }else{
            constexpr int motion[][2]={{511,-509},{-511,511},{0,-1},{1,0},
                {512,-4},{-8,-512},{-1024,1024},{1024,-1024},{256,-256}};
            const auto& mv=motion[i%std::size(motion)];
            store32(d,uint16_t(mv[0])|(uint32_t(mv[1])<<16));
        }
        store32(d+(intra?8:4),words|(n<<(intra?17:16)));
        for(uint32_t j=0;j<n;j++){
            auto token=(j<<5)|1;
            src.push_back(uint8_t(token));src.push_back(uint8_t(token>>8));
        }
        words+=(n+1)/2;
        src.resize(base+words*4,0);
    }
    store32(src.data(),words);
    Engine::validate(src,false,intra,p);
    auto data=compact(p,src,intra,packet);
    auto result=expand(p,data,intra,back);
    check(result.size()==src.size()&&std::equal(result.begin(),result.end(),src.begin()));
    rejects([&]{expand(p,data.first(2),intra,back);});
    rejects([&]{expand(p,data.first(data.size()-1),intra,back);});
    rejects([&]{expand(p,data,intra,std::span(back).first(result.size()-1));});
    rejects([&]{compact(p,src,intra,std::span(packet).first(data.size()-1));});
    store32(packet.data(),uint32_t(data.size()-2));
    rejects([&]{expand(p,data.first(data.size()-2),intra,back);});
    store32(packet.data(),uint32_t(data.size()));
    if(!intra){
        auto saved=load32(packet.data()+16);
        for(uint32_t bad:{257u,767u,257u<<10,767u<<10}){
            store32(packet.data()+16,(saved&0x7ff00000u)|0x80000000u|bad);
            rejects([&]{expand(p,data,false,back);});
        }
        for(uint32_t bad:{513u,1028u,512u|(1u<<16)}){
            store32(src.data()+16,bad);
            rejects([&]{compact(p,src,false,packet);});
        }
        store32(packet.data()+16,1537u<<20);
    }else packet[23]=7;
    rejects([&]{expand(p,data,intra,back);});
}

void budget(const Profile& p){
    check(p.capacity()<=expandedCapacity);
    check(p.packetLimit>=20+8*p.tiles);
    LinkBudget rate(p);
    rejects([&]{rate.charge(rate.available()+4);});
    std::deque<uint32_t> costs;
    std::mt19937 rnd(6117);
    uint32_t rolling=0;
    for(unsigned i=0;i<8000;i++){
        uint32_t cap=rate.available();
        check(cap>=p.packetLimit&&p.gpuIntraBytes(cap)<=expandedCapacity);
        uint32_t n=i%7<=2?cap:16+4*p.tiles+rnd()%(p.packetLimit-4*p.tiles-15);
        rate.charge(n);
        costs.push_back(vibe::wireCost(n+16));
        rolling+=costs.back();
        if(costs.size()>p.fps){rolling-=costs.front();costs.pop_front();}
        check(rolling<=(p.kbps-1500)*125);
    }
}
} // namespace
int main()try{
    rejects([]{ Profile::make(1921,1080,60,50000); });
    rejects([]{ Profile::make(1920,1081,60,50000); });
    rejects([]{ Profile::make(4096,4096,60,300000); });
    rejects([]{ Profile::make(3040,1904,165,82986); });
    rejects([]{ Profile::make(1280,720,241,90000); });
    rejects([]{ Profile::make(1280,720,60,300001); });
    for(auto p:{Profile::make(320,180,24,10000),Profile::make(638,358,60,20000),
                Profile::make(1920,1080,60,50000),Profile::make(2560,1600,120,80000),
                Profile::make(3040,1904,165,82987),Profile::make(3040,1904,165,300000),
                Profile::make(4096,2048,240,300000),Profile::make(4096,2048,24,300000)})
        budget(p);
    roundTrip(false);
    roundTrip(true);
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
