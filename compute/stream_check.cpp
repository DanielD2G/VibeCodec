#include "stream.hpp"
#include <fstream>
#include <iostream>
#include <deque>
using namespace vbc2;

int main(int argc,char** argv)try {
    if(argc!=8)throw std::runtime_error("vbc2stream width height fps kbps input.nv12 output.nv12 refreshInterval");
    auto p=Profile::make(std::stoul(argv[1]),std::stoul(argv[2]),std::stoul(argv[3]),std::stoul(argv[4]));
    int interval=std::stoi(argv[7]);
    if(interval<0)throw std::invalid_argument("Refresh interval cannot be negative");
    auto dir=std::filesystem::absolute(argv[0]).parent_path()/"shaders";
    Engine a(p),b(p);
    a.open(dir);b.open(dir,true);
    StreamEncoder enc(a);
    StreamDecoder dec(b);
    std::vector<uint8_t> input(p.rawSize()),cpu(p.rawSize()),client(p.rawSize());
    auto gpu=a.upload(input);
    std::ifstream file(argv[5],std::ios::binary);
    std::ofstream out(argv[6],std::ios::binary);
    if(!file||!out)throw std::runtime_error("open files");
    std::deque<uint32_t> ticks;
    uint32_t peak=0,window=0,count=0,visible=p.width*p.height*3/2;
    uint64_t bytes=0;
    unsigned independent=0;
    auto w=p.width;
    while(true){
        if(file.peek()==EOF)break;
        for(auto uv:{false,true}){
            auto start=uv?p.area():0u;
            auto h=p.height>>(uv?1:0);
            for(uint32_t y=0;y<(p.rows>>(uv?1:0));y++){
                auto d=input.data()+start+y*p.stride;
                if(y<h){
                    if(!file.read(reinterpret_cast<char*>(d),w))throw std::runtime_error("partial input");
                    for(uint32_t x=w;x<p.stride;x++)d[x]=d[x-(uv?2:1)];
                }else std::memcpy(d,d-p.stride,p.stride);
            }
        }
        a.update(gpu,input);
        bool refresh=interval>0&&count%interval==0;
        auto f=enc.encode(gpu,refresh);
        if(refresh&&count){
            // Inject a gap, then a delta that still depends on the lost frame.
            // Both must fail before the genuine refresh reopens the chain.
            auto bad=f;
            bad.header.kind=Motion;
            bad.header.index++;
            for(unsigned i=0;i<2;i++){
                bool rejected=false;
                try{dec.receive(bad);}catch(const std::runtime_error&){rejected=true;}
                if(!rejected)throw std::runtime_error("Accepted delta across loss");
                bad.header.index=f.header.index;
            }
        }
        if(f.header.kind==Intra)++independent;
        dec.receive(f);
        a.download(cpu,true);b.download(client);
        if(client!=cpu)throw std::runtime_error("reference drift at "+std::to_string(count));
        bytes+=f.header.bytes+16;
        auto cost=vibe::wireCost(f.header.bytes+16);
        window+=cost;
        ticks.push_back(cost);
        if(ticks.size()>p.fps){window-=ticks.front();ticks.pop_front();}
        peak=std::max(peak,window);
        if(peak>(p.kbps-1500)*125)throw std::runtime_error("rate violation");
        for(uint32_t y=0;y<visible/w;y++){
            auto off=y<p.height?y*p.stride:p.area()+(y-p.height)*p.stride;
            out.write(reinterpret_cast<const char*>(client.data()+off),w);
        }
        ++count;
    }
    out.close();
    if(!count||!out)throw std::runtime_error("missing frames");
    std::cout<<"verified="<<count<<" payloadMbps="<<8.e-6*bytes*p.fps/count<<" rollingBytes="<<peak<<" independent="<<independent<<"\n";
    return 0;
}catch(const std::exception& ex){
    std::cerr<<ex.what()<<'\n';return 1;
}
