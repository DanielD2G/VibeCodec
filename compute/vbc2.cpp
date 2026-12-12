#include "codec.hpp"
#include "device.hpp"
#include <cstring>

namespace {
using namespace vbc2;
using Bytes = std::vector<uint8_t>;
struct Codec {
    Engine vk;
    Decoder decoder{vk};
    Bytes nv12=Bytes(rawSize), local=Bytes(rawSize);
    void write(std::ostream& out,bool compare){
        vk.download(nv12);
        if(compare){
            vk.download(local,true);
            if(local!=nv12)throw std::runtime_error("Encoder and decoder drift");
        }
        out.write(reinterpret_cast<const char*>(nv12.data()),rawSize);
    }
};

int pack(Codec& c,const char* input,const char* output){
    std::ifstream in(input,std::ios::binary);
    if(!in)throw std::runtime_error("Cannot open NV12");
    std::ofstream out(output,std::ios::binary);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    Encoder encoder(c.vk);
    Buffer slot{};
    while(in.read(reinterpret_cast<char*>(c.nv12.data()),rawSize)){
        if(!slot.handle)slot=c.vk.upload(c.nv12);
        else c.vk.update(slot,c.nv12);
        Frame f=encoder.encode(slot);
        out.write(reinterpret_cast<const char*>(&f.header),sizeof f.header);
        out.write(reinterpret_cast<const char*>(f.payload.data()),f.payload.size());
    }
    if(!in.eof()||in.gcount()||!slot.handle)throw std::runtime_error("Invalid NV12");
    out.close();
    return 0;
}

int unpack(Codec& c,const char* input,const char* output){
    std::ifstream in(input,std::ios::binary);
    if(!in)throw std::runtime_error("Cannot open VBC2 file");
    std::ofstream out(output,std::ios::binary);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    Record record;
    uint32_t n=0;
    while(record.read(in,n++)){
        c.decoder.receive(record.view());
        c.write(out,false);
    }
    out.close();
    return 0;
}

int run(Codec& c,const char* input,const std::string& prefix,int loops,bool live){
    if(loops<1 || loops>600)throw std::invalid_argument("Invalid loop count");
    std::ifstream file(input,std::ios::binary);
    if(!file)throw std::runtime_error("Cannot open NV12");
    std::vector<Buffer> frames;
    while(file.read(reinterpret_cast<char*>(c.nv12.data()),rawSize)){
        if(frames.size()==256)throw std::invalid_argument("Maximum 256 resident frames");
        frames.push_back(c.vk.upload(c.nv12));
    }
    if(!file.eof()||file.gcount()||frames.empty()) throw std::runtime_error("Invalid NV12");
    std::ofstream csv(prefix+".csv"),stream(prefix+".vbc2",std::ios::binary), reconstructed;
    for(auto f:{&csv,&stream}) f->exceptions(std::ios::badbit|std::ios::failbit);
    if(!live){
        reconstructed.open(prefix+".nv12",std::ios::binary);
        reconstructed.exceptions(std::ios::badbit|std::ios::failbit);
    }
    csv<<"frame,us,dec_us,total_us,bytes,wire,kind,cutoff,high,late_us,missed\n";
    {
        // A separate warm-up GOP has no reference or rate state in common
        // with the timed run. The timed encoder starts with a fresh key.
        Encoder warm(c.vk);
        Decoder sink(c.vk);
        for(unsigned i=0;i<32;i++)sink.receive(warm.encode(frames[i%frames.size()]));
    }
    Encoder encoder(c.vk);
    uint32_t seq=0;
    Pacer pacer;
    auto epoch=Clock::now();
    auto due=[&](uint32_t n){return epoch+std::chrono::nanoseconds(1000000000LL*n/vibe::fps);};
    for(int loop=0;loop<loops;loop++){
        for(const auto& f:frames){
            if(live)pacer.wait(due(seq));
            auto start=Clock::now();
            Frame frame=encoder.encode(f);
            auto encoded=Clock::now();
            c.decoder.receive(frame);
            auto end=Clock::now();
            auto [header,payload,cutoff,high]=frame;
            if(!loop){
                stream.write(reinterpret_cast<const char*>(&header),sizeof header);
                if(header.bytes)stream.write(reinterpret_cast<const char*>(payload.data()),header.bytes);
                if(!live)c.write(reconstructed,true);
            }
            using Us=std::chrono::duration<double,std::micro>;
            csv<<seq<<','<<Us(encoded-start).count()<<','<<Us(end-encoded).count()<<','
               <<Us(end-start).count()<<','<<header.bytes+16<<','<<vibe::wireCost(header.bytes+16)
               <<','<<header.kind<<','<<cutoff<<','<<high<<','<<(live?Us(start-due(seq)).count():0)
               <<','<<(live && end>due(seq+1))<<'\n';
            ++seq;
        }
    }
    if(!live)reconstructed.close();
    stream.close(); csv.close();
    return 0;
}
} // namespace

int main(int argc,char**argv)try{
    if(argc<4)throw std::runtime_error("vbc2 encode|live IN.nv12 PREFIX [loops] or vbc2 pack|decode IN OUT");
    std::string mode=argv[1];
    auto checkDest=[&](std::string file){
        if(std::filesystem::exists(file)&&std::filesystem::equivalent(argv[2],file))
            throw std::runtime_error("Input equals output");
    };
    if(mode=="encode"||mode=="live"){
        for(auto ext:{".csv",".vbc2",".nv12"})checkDest(std::string(argv[3])+ext);
    }else checkDest(argv[3]);
    Codec c;
    c.vk.open(std::filesystem::absolute(argv[0]).parent_path()/"shaders",mode=="decode");
    if(mode=="decode")return unpack(c,argv[2],argv[3]);
    if(mode=="pack")return pack(c,argv[2],argv[3]);
    if(mode!="encode" && mode!="live")throw std::invalid_argument("Unknown mode");
    return run(c,argv[2],argv[3],argc>4?std::stoi(argv[4]):1,mode=="live");
}catch(const std::exception& e){
    std::cerr<<"Error: "<<e.what()<<"\n";
    return 1;
}
