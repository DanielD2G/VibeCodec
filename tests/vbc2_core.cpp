#include "codec.hpp"
#include <iostream>
#include <random>
#include <sstream>

using namespace vbc2;
void require(bool ok){
    if(!ok)throw std::runtime_error("Test failed");
}
template<class F> void rejects(F f){
    try{ f(); }
    catch(const std::runtime_error&){ return; }
    throw std::runtime_error("Accepted invalid VBC2 record");
}

int main()try{
    Rate rate;
    std::mt19937 random(20261212);
    for(unsigned i=0;i<200000;++i){
        uint32_t n=rate.available();
        require(n>=capacity && n<=intraCapacity);
        if(i%1200>600)n=4*(1+random()%(n/4));
        rate.charge(n);
    }
    rejects([]{ checkHeader({magic,0,Motion,4},0); });
    rejects([]{ checkHeader({magic,0,Palette,4},1); });
    rejects([]{ checkHeader({magic,1,1,4},1); });
    rejects([]{ checkHeader({magic,1,Intra,intraCapacity+1},1); });
    rejects([]{ std::istringstream in("VBC2"); Record r; r.read(in,0); });
    rejects([]{ std::istringstream in(""); Record r; r.read(in,0); });
    std::vector<uint32_t> words;
    auto data=[&]{return Data(reinterpret_cast<uint8_t*>(words.data()),4*words.size());};
    words.resize(prefix);
    Engine::validate(data());
    words[4]=193;
    rejects([&]{Engine::validate(data());});
    words[4]=0; words[5]=1u<<16;
    rejects([&]{Engine::validate(data());});
    words.assign(intraPrefix,0);
    Engine::validate(data(),false,true);
    words[6]=1u<<17;
    rejects([&]{Engine::validate(data(),false,true);});
    words.assign(palettePrefix,0xff808010);
    words[0]=0;
    Engine::validate(data(),true);
    words[4]=0;
    rejects([&]{Engine::validate(data(),true);});
    words.resize(palettePrefix+7);
    words[0]=7;
    Engine::validate(data(),true);
    words[palettePrefix+1]=3;
    rejects([&]{Engine::validate(data(),true);});
    std::cout<<"Rate reservoir, sequence and all directory types passed\n";
}catch(const std::exception& e){
    std::cerr<<e.what()<<"\n";
    return 1;
}
