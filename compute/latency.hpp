#pragma once
#ifdef __ANDROID__
#include <sched.h>
#include <unistd.h>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace vbc2 {
// Scope these requests to the calling thread. Respect Android's allowed
// processors and continue normally if the scheduler rejects a request.
class DecodeThread {
    cpu_set_t saved{};
    bool pinned=false;
    void fastest(){
        if(sched_getaffinity(0,sizeof saved,&saved))return;
        cpu_set_t cluster{};
        unsigned best=0;
        for(int i=0;i<CPU_SETSIZE;i++){
            if(!CPU_ISSET(i,&saved))continue;
            unsigned khz=0;
            std::ifstream in("/sys/devices/system/cpu/cpu"+std::to_string(i)+"/cpufreq/cpuinfo_max_freq");
            if(!(in>>khz)||!khz)continue;
            if(khz>best){CPU_ZERO(&cluster);best=khz;}
            if(khz==best)CPU_SET(i,&cluster);
        }
        if(best && !sched_setaffinity(0,sizeof cluster,&cluster)){
            pinned=true;
            std::cerr<<"Decoder cluster kHz="<<best<<" cpus="<<CPU_COUNT(&cluster)<<"\n";
        }
    }
public:
    DecodeThread(){
        if(!std::getenv("VBC_DEFAULT_CPU"))fastest();
    }
    DecodeThread(const DecodeThread&)=delete;
    ~DecodeThread(){
        if(pinned)sched_setaffinity(0,sizeof saved,&saved);
    }
};
}
#endif
