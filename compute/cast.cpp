// A bounded live sender for Clue's experimental SDR receiver.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "cast.hpp"
#include "desktop.hpp"
#include <memory>
#include <fstream>
#include <iostream>
using namespace cast;

struct Link {
    SOCKET s=INVALID_SOCKET;
    explicit Link(const char* address,unsigned port){
        WSADATA init{};
        if(WSAStartup(MAKEWORD(2,2),&init))throw std::runtime_error("Winsock");
        s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        sockaddr_in peer{};
        peer.sin_family=AF_INET;
        peer.sin_port=htons(port);
        if(!port||port>65535||inet_pton(AF_INET,address,&peer.sin_addr)!=1)throw std::runtime_error("Endpoint");
        for(int i=0;;i++){
            if(!connect(s,reinterpret_cast<sockaddr*>(&peer),sizeof peer))break;
            if(i==12)throw std::runtime_error("Cannot reach Clue, socket error "+std::to_string(WSAGetLastError()));
            Sleep(150);
        }
        int on=1,ms=6000;
        setsockopt(s,IPPROTO_TCP,TCP_NODELAY,(char*)&on,sizeof on);
        for(int key:{SO_SNDTIMEO,SO_RCVTIMEO})setsockopt(s,SOL_SOCKET,key,(char*)&ms,sizeof ms);
    }
    ~Link(){closesocket(s);WSACleanup();}
    void write(const void* data,int bytes){
        auto p=static_cast<const char*>(data);
        while(bytes>0){
            int n=send(s,p,bytes,0);
            if(n<=0)throw std::runtime_error("Disconnected on send");
            bytes-=n;p+=n;
        }
    }
    template<class T> T read(){
        T obj{};
        size_t done=0;
        while(done<sizeof obj){
            int n=recv(s,reinterpret_cast<char*>(&obj)+done,int(sizeof obj-done),0);
            if(n<=0)throw std::runtime_error("Missing response, socket error "+std::to_string(WSAGetLastError()));
            done+=n;
        }
        return obj;
    }
    void sync(std::ostream& out,int phase){
        for(int i=0;i<probes;i++){
            int64_t t=now();
            write(&t,sizeof t);
            auto p=read<Probe>();
            auto end=now();
            if(p.sent!=t||p.received>p.reply)throw std::runtime_error("Bad clock echo");
            out<<phase<<','<<t<<','<<p.received<<','<<p.reply<<','<<end<<'\n';
        }
    }
};
struct Entry{
    int64_t start,prepared,encoded,sent,acked;
    uint32_t bytes,kind;
    Ack remote;
};
int main(int argc,char** argv)try{
    if(argc!=7)throw std::invalid_argument("vbc2cast HOST PORT TICKET SECONDS INPUT.nv12|--desktop OUTPUT_DIRECTORY");
    unsigned seconds=std::stoul(argv[4]);
    if(!seconds||seconds>maxSeconds||std::strlen(argv[3])!=32)throw std::invalid_argument("Invalid session");
    unsigned count=seconds*vibe::fps;
    std::filesystem::path root=argv[6];
    std::filesystem::create_directories(root);
    std::ofstream clock(root/"clocks.csv"),csv(root/"frames.csv");
    clock.exceptions(std::ios::badbit|std::ios::failbit);
    csv.exceptions(std::ios::badbit|std::ios::failbit);
    clock<<"phase,hostSend,deviceReceive,deviceSend,hostReceive\n";
    csv<<"index,kind,bytes,start,prepared,encoded,sent,received,decoded,submitted,completed,acked\n";
    Engine vk;
    vk.open(std::filesystem::absolute(argv[0]).parent_path()/"shaders");

    std::vector<uint8_t> plane(rawSize),packet(sizeof(Header)+intraCapacity);
    std::vector<Buffer> frames;
    std::unique_ptr<Desktop> mirror;
    if(std::string(argv[5])=="--desktop"){
        if(std::string(argv[1])!="127.0.0.1")throw std::invalid_argument("Desktop requires an ADB forward");
        mirror=std::make_unique<Desktop>();
        frames.push_back(vk.upload(plane));
        mirror->sample(vk,frames[0]);
    }else{
        std::ifstream src(argv[5],std::ios::binary);
        if(!src)throw std::runtime_error("Open source");
        while(src.read((char*)plane.data(),rawSize)){
            if(frames.size()==256)throw std::runtime_error("Limit is 256 raw source pictures");
            frames.push_back(vk.upload(plane));
        }
        if(frames.empty()||src.gcount()||!src.eof())throw std::runtime_error("Expected whole NV12 pictures");
    }
    unsigned updates=0;
    Encoder warm(vk);
    for(auto& frame:frames)warm.encode(frame);
    Encoder encoder(vk);
    std::vector<Entry> rows(count);
    const auto port=std::stoul(argv[2]);
    if(!port || port>65535)throw std::invalid_argument("Bad port");
    Link link(argv[1],port);
    Hello h{profile,width,height,vibe::fps,count,{}};
    std::memcpy(h.ticket,argv[3],32);
    link.write(&h,sizeof h);
    if(link.read<uint32_t>()!=profile)throw std::runtime_error("Missing Clue VBC2 capability");
    link.sync(clock,0);
    auto collect=[&](unsigned i){
        auto& e=rows[i];
        e.remote=link.read<Ack>();
        e.acked=now();
        if(e.remote.frame!=i)throw std::runtime_error("Unexpected acknowledgement");
    };
    // Up to one frame may be travelling behind the picture being drawn.
    // Backpressure pauses source sampling, never discards a reference.
    int64_t epoch=now();
    for(unsigned i=0;i<count;i++){
        if(i>=2)collect(i-2);
        auto& e=rows[i];
        int64_t target=epoch+int64_t(i)*1000000000/vibe::fps;
        if(i>=vibe::fps)target=std::max<int64_t>(target,rows[i-vibe::fps].start+1000000000);
        // Slew back to the 165 Hz grid after jitter. Never emit a burst
        // of queued frames or put more than 165 starts into one second.
        if(i)target=std::max<int64_t>(target,rows[i-1].start+3500000);
        if(target-now()>3000000)Sleep(1);
        while(now()<target)YieldProcessor();
        e.start=now();
        epoch=std::max<int64_t>(epoch,e.start-int64_t(i+1)*1000000000/vibe::fps);
        if(mirror && mirror->sample(vk,frames[0]))++updates;
        e.prepared=now();
        auto f=encoder.encode(frames[i%frames.size()]);
        e.encoded=now();
        e.bytes=sizeof(Header)+f.header.bytes;
        e.kind=f.header.kind;
        std::memcpy(packet.data(),&f.header,sizeof(Header));
        std::memcpy(packet.data()+sizeof(Header),f.payload.data(),f.payload.size());
        link.write(packet.data(),e.bytes);
        e.sent=now();
    }
    collect(count-2);collect(count-1);
    link.sync(clock,1);
    const auto remote=link.read<uint64_t>();
    vk.download(plane,true);
    const auto local=digest(plane);
    for(unsigned i=0;i<count;i++){
        auto& e=rows[i];auto& a=e.remote;
        csv<<i<<','<<e.kind<<','<<e.bytes<<','<<e.start<<','<<e.prepared<<','<<e.encoded<<','<<e.sent<<','
           <<a.received<<','<<a.decoded<<','<<a.submitted<<','<<a.completed<<','<<e.acked<<'\n';
    }
    csv.close();clock.close();
    std::cout<<"frames="<<count<<" seconds="<<(rows.back().acked-rows.front().start)*1e-9
             <<" host="<<std::hex<<local<<" device="<<remote<<std::dec<<"\n";
    if(mirror)std::cout<<"desktop_updates="<<updates<<"\n";
    if(local!=remote)throw std::runtime_error("End-of-session NV12 mismatch");
    return 0;
}catch(const std::exception& e){std::cerr<<"Error: "<<e.what()<<"\n";return 1;}
