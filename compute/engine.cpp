#include "engine.hpp"
#ifdef __ANDROID__
#include <vulkan/vulkan_android.h>
#endif
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace vbc2 {
namespace {
void check(VkResult status,const char* call) {
    if(status!=VK_SUCCESS) throw std::runtime_error(std::string(call)+" Vulkan status "+std::to_string(status));
}
#define VK_CHECK(expr) check((expr),#expr)
constexpr uint32_t local=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
constexpr uint32_t cpu=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
constexpr uint32_t cached=cpu|VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
// Includes the uncompressed directory and worst-case per-tile alignment.
constexpr uint32_t storageLimit=416*1024;
constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
constexpr auto read=VK_ACCESS_SHADER_READ_BIT;
constexpr auto write=VK_ACCESS_SHADER_WRITE_BIT;
}
Engine::~Engine(){
    if(device){
        // A lost packet or validation exception must not strand the queue.
        if(pending>=0){
            auto& args=slots[pending].groups;
            std::memset(args.host,0,args.size);
            release();
        }
        vkDeviceWaitIdle(device);
        for(auto& slot:slots)vkDestroyFence(device,slot.done,nullptr);
        vkDestroySemaphore(device,timeline,nullptr);
        for(auto& b:owned){
            if(b.host) vkUnmapMemory(device,b.memory);
            vkDestroyBuffer(device,b.handle,nullptr);
            vkFreeMemory(device,b.memory,nullptr);
        }
        for(auto pipe:pipes)vkDestroyPipeline(device,pipe,nullptr);
        vkDestroyPipelineLayout(device,layout,nullptr);
        vkDestroyDescriptorPool(device,descriptors,nullptr);
        vkDestroyDescriptorSetLayout(device,bindings,nullptr);
        vkDestroyFence(device,fence,nullptr);
        vkDestroyCommandPool(device,pool,nullptr);
        vkDestroyDevice(device,nullptr);
    }
    if(instance)vkDestroyInstance(instance,nullptr);
}
Buffer Engine::allocate(size_t n,VkMemoryPropertyFlags flags,VkBufferUsageFlags extra){
    auto& b=owned.emplace_back();
    b.size=n;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=n;
    info.usage=extra|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK_CHECK(vkCreateBuffer(device,&info,nullptr,&b.handle));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device,b.handle,&req);
    uint32_t i=0;
    while(i<memory.memoryTypeCount && (!(req.memoryTypeBits & (1u<<i)) ||
          (memory.memoryTypes[i].propertyFlags&flags)!=flags)) ++i;
    if(i==memory.memoryTypeCount && flags==cached){
        i=0;
        while(i<memory.memoryTypeCount && (!(req.memoryTypeBits & (1u<<i)) ||
              (memory.memoryTypes[i].propertyFlags&cpu)!=cpu)) ++i;
    }
    if(i==memory.memoryTypeCount)throw std::runtime_error("Required Vulkan memory type unavailable");
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize=req.size;
    alloc.memoryTypeIndex=i;
    VK_CHECK(vkAllocateMemory(device,&alloc,nullptr,&b.memory));
    VK_CHECK(vkBindBufferMemory(device,b.handle,b.memory,0));
    if(flags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT){
        void* ptr=nullptr;
        VK_CHECK(vkMapMemory(device,b.memory,0,n,0,&ptr));
        b.host=static_cast<uint8_t*>(ptr);
    }
    return b;
}
#ifdef __ANDROID__
void Engine::openFront(const std::filesystem::path& shaders,AHardwareBuffer* first,AHardwareBuffer* second){
    if(first==second)throw std::invalid_argument("Distinct front references required");
    for(auto output:{first,second}){
        if(!output)throw std::invalid_argument("Missing shared output");
        AHardwareBuffer_Desc desc{};
        AHardwareBuffer_describe(output,&desc);
        if(desc.format!=AHARDWAREBUFFER_FORMAT_BLOB || desc.width<profile.rawSize() ||
           !(desc.usage&AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER))
            throw std::invalid_argument("Expected I420-sized GPU buffer");
    }
    outputBuffers[0]=first;outputBuffers[1]=second;
    sharedOutput=true;
    open(shaders,true);
}
Buffer Engine::importOutput(AHardwareBuffer* outputBuffer){
    auto props=reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
        vkGetDeviceProcAddr(device,"vkGetAndroidHardwareBufferPropertiesANDROID"));
    if(!props)throw std::runtime_error("No AHB import support");
    VkAndroidHardwareBufferPropertiesANDROID p{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
    VK_CHECK(props(device,outputBuffer,&p));
    auto& b=owned.emplace_back();
    b.size=profile.rawSize();
    VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
    ext.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size=b.size;
    ci.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    ci.pNext=&ext;
    VK_CHECK(vkCreateBuffer(device,&ci,nullptr,&b.handle));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device,b.handle,&req);
    uint32_t types=p.memoryTypeBits & req.memoryTypeBits;
    if(!types||req.size>p.allocationSize)throw std::runtime_error("Incompatible AHB memory");
    VkImportAndroidHardwareBufferInfoANDROID imp{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
    imp.buffer=outputBuffer;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.pNext=&imp;
    alloc.allocationSize=p.allocationSize;
    alloc.memoryTypeIndex=std::countr_zero(types);
    VK_CHECK(vkAllocateMemory(device,&alloc,nullptr,&b.memory));
    VK_CHECK(vkBindBufferMemory(device,b.handle,b.memory,0));
    return b;
}
#endif

// The front-buffer presenter reads the latest I420 reference directly.
// Transfer both references together so the same pair can be reused after
// a drain or a readback. The GL fence must complete before each acquire.
void Engine::transferOwnership(VkCommandBuffer target,bool acquire){
    if(!sharedOutput)return;
    VkBufferMemoryBarrier barriers[2]{};
    for(unsigned i=0;i<2;i++){
        auto& b=barriers[i];
        b.sType=VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        b.buffer=decRef[i].handle;
        b.size=VK_WHOLE_SIZE;
        b.srcQueueFamilyIndex=acquire?VK_QUEUE_FAMILY_FOREIGN_EXT:family;
        b.dstQueueFamilyIndex=acquire?family:VK_QUEUE_FAMILY_FOREIGN_EXT;
        b.srcAccessMask=acquire?0:read|write|VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask=acquire?read|write|VK_ACCESS_TRANSFER_READ_BIT:0;
    }
    vkCmdPipelineBarrier(target,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0,0,nullptr,2,barriers,0,nullptr);
}
void Engine::open(const std::filesystem::path& path,bool receiveOnly){
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName="VibeCodec";
#ifdef __ANDROID__
    const bool mobile=receiveOnly;
#else
    const bool mobile=receiveOnly && std::getenv("VBC_MOBILE");
#endif
    uint32_t version=VK_API_VERSION_1_1;
    if(mobile)VK_CHECK(vkEnumerateInstanceVersion(&version));
    app.apiVersion=std::min(version,VK_API_VERSION_1_2);
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo=&app;
    VK_CHECK(vkCreateInstance(&ici,nullptr,&instance));
    uint32_t n=0;
    VK_CHECK(vkEnumeratePhysicalDevices(instance,&n,nullptr));
    std::vector<VkPhysicalDevice> devices(n);
    VK_CHECK(vkEnumeratePhysicalDevices(instance,&n,devices.data()));
    for(auto candidate:devices) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(candidate,&props);
#ifdef _WIN32
        if(std::getenv("VBC_CPU_TEST")) {
            if(props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_CPU)continue;
        }else if(props.vendorID!=0x10de)continue;
#endif
        if(props.limits.maxPerStageDescriptorStorageBuffers<6 || props.limits.maxDescriptorSetStorageBuffers<6 ||
           props.limits.maxComputeWorkGroupInvocations<256 || props.limits.maxComputeWorkGroupSize[0]<256)continue;
        std::cerr<<"Vulkan "<<props.deviceName<<"\n";
        gpu=candidate;
        break;
    }
    if(!gpu)throw std::runtime_error("No suitable Vulkan device");
    vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
    while(family<n && !(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT))++family;
    if(family==n) throw std::runtime_error("No compute queue");
    std::cerr<<"Compute family "<<family<<"\n";
    float priority=1;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueCount=1; qci.queueFamilyIndex=family; qci.pQueuePriorities=&priority;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount=1; dci.pQueueCreateInfos=&qci;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu,&properties);
    VkPhysicalDeviceTimelineSemaphoreFeatures feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    if(mobile && !std::getenv("VBC_DIRECT") &&
       std::min(app.apiVersion,properties.apiVersion)>=VK_API_VERSION_1_2)supported.pNext=&feature;
    vkGetPhysicalDeviceFeatures2(gpu,&supported);
    VkPhysicalDeviceFeatures enabled{};
    enabled.shaderInt16=mobile && supported.features.shaderInt16;
    dci.pEnabledFeatures=&enabled;
    if(feature.timelineSemaphore)dci.pNext=&feature;
#ifdef __ANDROID__
    const char* extensions[]={VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME,
                              VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
    if(sharedOutput){
        if(!feature.timelineSemaphore)throw std::runtime_error("Shared output requires timeline semaphores");
        dci.enabledExtensionCount=2;
        dci.ppEnabledExtensionNames=extensions;
    }
#endif
    VK_CHECK(vkCreateDevice(gpu,&dci,nullptr,&device));
    if(feature.timelineSemaphore){
        signalHost=reinterpret_cast<PFN_vkSignalSemaphore>(vkGetDeviceProcAddr(device,"vkSignalSemaphore"));
        if(!signalHost)throw std::runtime_error("Missing Vulkan host signal");
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        info.pNext=&type;
        VK_CHECK(vkCreateSemaphore(device,&info,nullptr,&timeline));
    }
    if(mobile)std::cerr<<"Receiver int16="<<enabled.shaderInt16<<" timeline="<<(timeline!=VK_NULL_HANDLE)<<"\n";
    vkGetDeviceQueue(device,family,0,&queue);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(device,&fi,nullptr,&fence));
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex=family;
    pci.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_CHECK(vkCreateCommandPool(device,&pci,nullptr,&pool));
    VkCommandBufferAllocateInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cbi.commandPool=pool; cbi.commandBufferCount=1;
    VK_CHECK(vkAllocateCommandBuffers(device,&cbi,&cmd));
    VkDescriptorSetLayoutBinding slots[6]{};
    for(unsigned i=0;i<6;i++)slots[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount=6; li.pBindings=slots;
    VK_CHECK(vkCreateDescriptorSetLayout(device,&li,nullptr,&bindings));
    const uint32_t sets=timeline?3:1;
    VkDescriptorPoolSize count{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,6*sets};
    VkDescriptorPoolCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    di.maxSets=sets; di.poolSizeCount=1; di.pPoolSizes=&count;
    VK_CHECK(vkCreateDescriptorPool(device,&di,nullptr,&descriptors));
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool=descriptors; ai.descriptorSetCount=1; ai.pSetLayouts=&bindings;
    VK_CHECK(vkAllocateDescriptorSets(device,&ai,&set));
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount=1; pi.pSetLayouts=&bindings;
    VK_CHECK(vkCreatePipelineLayout(device,&pi,nullptr,&layout));
    const char* names[]={"search","analyze","threshold","pack","restore","refine","palette","unpalette","intra","refresh","nv12in","nv12out"};
    if(enabled.shaderInt16)names[4]="restore16";
    for(unsigned i=0;i<pipes.size();i++){
        if(receiveOnly&&i!=4&&i!=7&&i!=9&&i!=11)continue;
        std::ifstream file(path/(std::string(names[i])+".spv"),std::ios::binary|std::ios::ate);
        std::streamoff size=file.tellg();
        if(size<=0||size%4||size>1048576)throw std::runtime_error(std::string("Bad shader ")+names[i]);
        std::vector<uint32_t> code(size/4);
        if(!file.seekg(0).read(reinterpret_cast<char*>(code.data()),size)) throw std::runtime_error("Read shader");
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize=size; mi.pCode=code.data();
        VkShaderModule module{};
        VK_CHECK(vkCreateShaderModule(device,&mi,nullptr,&module));
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cp.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
        cp.stage.module=module; cp.stage.pName="main"; cp.layout=layout;
        // Standalone decode shares Y with the final NV12 output. Keep U,V
        // separately at the end so the next picture can still reference them.
        const uint32_t values[]={
            receiveOnly&&!sharedOutput ? profile.area()/2 : 0u,
            profile.stride,profile.rows,profile.tiles,profile.maxWords,profile.flexible?1u:0u};
        VkSpecializationMapEntry entries[6]{};
        for(uint32_t k=0;k<6;k++)entries[k]={k,k*4,4};
        VkSpecializationInfo specialization{6,entries,sizeof values,values};
        cp.stage.pSpecializationInfo=&specialization;
        auto status=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&cp,nullptr,&pipes[i]);
        vkDestroyShaderModule(device,module,nullptr);
        check(status,"pipeline");
    }
#ifdef __ANDROID__
    if(sharedOutput){
        for(int i=0;i<2;i++)decRef[i]=importOutput(outputBuffers[i]);
    }else
#endif
    for(auto& f:decRef) f=allocate(receiveOnly?2*profile.area():profile.rawSize(),local);
    if(!receiveOnly)display=allocate(profile.rawSize(),local);
    surface=allocate(profile.rawSize(),cached);

    received=allocate(storageLimit,local|cpu);
    if(receiveOnly){
        scratch=allocate(256,local);
        if(timeline)for(unsigned i=0;i<2;i++)recordReceiver(i);
        return;
    }
    for(auto& f:encRef) f=allocate(profile.rawSize(),local);
    work=allocate(profile.rawSize(),local);
    packet=allocate(storageLimit,local);
    readback=allocate(storageLimit,cached);
    scratch=allocate(4*(64+profile.tiles*(profile.flexible?448:400)),local);
}
void Engine::begin(){
    VK_CHECK(vkResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    info.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd,&info));
}
void Engine::barrier(VkPipelineStageFlags src,VkAccessFlags writes,VkPipelineStageFlags dst,VkAccessFlags reads){
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask=writes; b.dstAccessMask=reads;
    vkCmdPipelineBarrier(cmd,src,dst,0,1,&b,0,nullptr,0,nullptr);
}
void Engine::finish(){
    barrier(compute|transfer,write|VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT|compute|transfer,
            VK_ACCESS_HOST_READ_BIT|read|VK_ACCESS_TRANSFER_READ_BIT);
    VK_CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1; submit.pCommandBuffers=&cmd;
    VK_CHECK(vkResetFences(device,1,&fence));
    VK_CHECK(vkQueueSubmit(queue,1,&submit,fence));
    wait(fence);
}
void Engine::wait(VkFence completion){
#ifdef __ANDROID__
    const int spin=sharedOutput?1750:1250;
#else
    constexpr int spin=650;
#endif
    // Cap active waiting. A long GPU queue must yield the CPU.
    auto until=std::chrono::steady_clock::now()+std::chrono::microseconds(spin);
    do{
        auto status=vkGetFenceStatus(device,completion);
        if(status==VK_SUCCESS)return;
        if(status!=VK_NOT_READY)check(status,"poll GPU");
    }while(std::chrono::steady_clock::now()<until);
    uint64_t timeout=1000000000;
#ifdef _WIN32
    // Software Vulkan under a restricted CPU affinity can take several
    // seconds on a full resolution frame. Never change the GPU watchdog.
    if(std::getenv("VBC_CPU_TEST"))timeout=15000000000ULL;
#endif
    VK_CHECK(vkWaitForFences(device,1,&completion,VK_TRUE,timeout));
}
void Engine::bind(const std::array<Buffer,6>& buffers,VkCommandBuffer target,VkDescriptorSet targetSet){
    VkDescriptorBufferInfo infos[6]{};
    VkWriteDescriptorSet writes[6]{};
    for(unsigned i=0;i<6;i++){
        infos[i]={buffers[i].handle,0,buffers[i].size};
        writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet=targetSet; writes[i].dstBinding=i; writes[i].descriptorCount=1;
        writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo=&infos[i];
    }
    vkUpdateDescriptorSets(device,6,writes,0,nullptr);
    vkCmdBindDescriptorSets(target,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&targetSet,0,nullptr);
}
void Engine::stage(unsigned pass,uint32_t count){
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipes[pass]);
    vkCmdDispatch(cmd,count,1,1);
    barrier(compute,write,compute|transfer,read|write|VK_ACCESS_TRANSFER_READ_BIT);
}
void Engine::update(Buffer b,Data data){
    if(data.size()!=profile.rawSize()||b.size!=profile.rawSize()||!b.host)throw std::invalid_argument("Expected full NV12 surface");
    std::memcpy(b.host,data.data(),profile.rawSize());
}
Buffer Engine::upload(Data data){
    auto frame=allocate(profile.rawSize(),local|cpu);
    update(frame,data);
    return frame;
}
Data Engine::encode(Buffer input,uint32_t intraBytes){
    if(intraBytes && (intraBytes<4*(profile.intraPrefix()+(profile.tiles+1)/2)||intraBytes>storageLimit))
        throw std::invalid_argument("Invalid intra budget");
    begin();
    bind({work,encRef[enc],encRef[1-enc],packet,scratch,input});
    stage(10,((profile.area()/4+profile.area()/16+255)/256));
    if(intraBytes){
        vkCmdFillBuffer(cmd,packet.handle,0,12,0);
        vkCmdFillBuffer(cmd,packet.handle,12,4,intraBytes/4-profile.intraPrefix());
        vkCmdFillBuffer(cmd,packet.handle,16,12*profile.tiles,0);
    }else vkCmdFillBuffer(cmd,packet.handle,0,16,0);
    vkCmdFillBuffer(cmd,scratch.handle,0,256,0);
    barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,compute,read|write);
    if(intraBytes)stage(8,profile.tiles);
    else { stage(0,profile.tiles); stage(5,profile.tiles); stage(1,profile.tiles); }
    stage(2,1); stage(3,profile.tiles);
    VkBufferCopy copy{0,0,intraBytes ? intraBytes : profile.capacity()};
    vkCmdCopyBuffer(cmd,packet.handle,readback.handle,1,&copy);
    stage(intraBytes?9:4,profile.tiles);
    finish();
    enc=1-enc;
    uint32_t words;
    std::memcpy(&words,readback.host,4);
    if(words>(intraBytes?intraBytes/4-profile.intraPrefix():profile.maxWords))throw std::runtime_error("Token overflow");
    return {readback.host,((intraBytes?profile.intraPrefix():profile.prefix())+words)*4};
}
Data Engine::palette(Buffer input){
    begin();
    bind({work,encRef[enc],encRef[1-enc],packet,scratch,input});
    stage(10,((profile.area()/4+profile.area()/16+255)/256));
    vkCmdFillBuffer(cmd,packet.handle,0,16,0);
    barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,compute,read|write);
    stage(6,profile.tiles);
    VkBufferCopy copy{0,0,paletteCapacity};
    vkCmdCopyBuffer(cmd,packet.handle,readback.handle,1,&copy);
    stage(7,profile.tiles);
    finish();
    uint32_t words;
    std::memcpy(&words,readback.host,4);
    if(words>paletteCapacity/4-profile.palettePrefix())return {};
    enc=1-enc;
    return {readback.host,(profile.palettePrefix()+words)*4};
}
void Engine::validate(Data data,bool palette,bool intra,const Profile& profile){
    auto word=[&](size_t i){uint32_t x;std::memcpy(&x,data.data()+i*4,4);return x;};
    if(intra){
        if(data.size()<4*profile.intraPrefix()||data.size()>storageLimit||data.size()%4||
           word(0)!=data.size()/4-profile.intraPrefix())throw std::runtime_error("Bad intra size");
        for(unsigned i=0;i<profile.tiles;i++){
            uint32_t h=word(6+3*i);
            if((h>>17)>1536||(h&131071)+((h>>17)+1)/2>word(0))throw std::runtime_error("Bad intra tile");
        }
        return;
    }
    if(palette){
        if(data.size()<4*profile.palettePrefix()||data.size()>paletteCapacity||data.size()%4||
           word(0)!=data.size()/4-profile.palettePrefix())throw std::runtime_error("Bad palette size");
        for(unsigned i=0;i<profile.tiles;i++){
            uint32_t d=word(4+i);
            if((d>>24)==255)continue;
            unsigned start=d>>16;
            if(start+7>word(0))throw std::runtime_error("Bad palette offset");
            unsigned n=0,extra=0;
            for(unsigned j=1;j<=6;j++){
                uint32_t m=word(profile.palettePrefix()+start+j),high=m&0xaaaaaaaau;
                n+=std::popcount(high)+std::popcount(high&(m<<1));
                extra|=high&(m<<1);
            }
            if(start+7+(extra!=0)+(n+1)/2>word(0))throw std::runtime_error("Bad palette masks");
        }
        return;
    }
    if(data.size()<4*profile.prefix()||data.size()>profile.capacity()||data.size()%4)throw std::runtime_error("Bad motion frame length");
    if((word(0)+profile.prefix())*4!=data.size()||word(0)>profile.maxWords)throw std::runtime_error("Bad token count");
    for(unsigned i=0;i<profile.tiles;i++){
        uint32_t h=word(5+2*i);
        if((h>>16)>1536||(h&65535)+((h>>16)+1)/2>word(0))throw std::runtime_error("Bad tile bounds");
        auto m=word(4+2*i);
        const int maxMotion=profile.flexible?maxPairedMotion:192;
        if(std::abs(int(int16_t(m)))>maxMotion||std::abs(int(int16_t(m>>16)))>maxMotion)throw std::runtime_error("Bad motion vector");
    }
}
// Two reusable command buffers alternate the reference and output pictures.
// Only a semaphore value authorizes the GPU to read the new host-coherent
// packet and dispatch arguments. There is never a second picture in flight.
void Engine::recordReceiver(unsigned index){
    Slot& slot=slots[index];
    slot.groups=allocate(4*sizeof(VkDispatchIndirectCommand),cpu,VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(device,&fi,nullptr,&slot.done));
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool=descriptors; ai.descriptorSetCount=1; ai.pSetLayouts=&bindings;
    VK_CHECK(vkAllocateDescriptorSets(device,&ai,&slot.descriptors));
    VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ci.commandPool=pool; ci.commandBufferCount=1;
    VK_CHECK(vkAllocateCommandBuffers(device,&ci,&slot.commands));
    auto target=slot.commands;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK_CHECK(vkBeginCommandBuffer(target,&bi));
    auto out=decRef[1-index];
    bind({surface,decRef[index],out,received,scratch,out},target,slot.descriptors);
    VkMemoryBarrier visibility{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    visibility.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;
    visibility.dstAccessMask=read|VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    vkCmdPipelineBarrier(target,VK_PIPELINE_STAGE_HOST_BIT,compute|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                         0,1,&visibility,0,nullptr,0,nullptr);
    auto dispatch=[&](unsigned pipe,unsigned offset){
        vkCmdBindPipeline(target,VK_PIPELINE_BIND_POINT_COMPUTE,pipes[pipe]);
        vkCmdDispatchIndirect(target,slot.groups.handle,offset*sizeof(VkDispatchIndirectCommand));
    };
    // Exactly one of these three dispatches has non-zero dimensions.
    transferOwnership(target,true);
    dispatch(4,0);
    dispatch(7,1);
    dispatch(9,2);
    if(sharedOutput){
        transferOwnership(target,false);
    }else{
        visibility.srcAccessMask=write;
        visibility.dstAccessMask=read|write;
        vkCmdPipelineBarrier(target,compute,compute,0,1,&visibility,0,nullptr,0,nullptr);
        dispatch(11,3);
        visibility.dstAccessMask=read|VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(target,compute,compute|transfer,0,1,&visibility,0,nullptr,0,nullptr);
    }
    VK_CHECK(vkEndCommandBuffer(target));
}
void Engine::enqueue(unsigned index){
    auto& slot=slots[index];
    ++value;
    VkTimelineSemaphoreSubmitInfo ti{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    ti.waitSemaphoreValueCount=1; ti.pWaitSemaphoreValues=&value;
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1; si.pCommandBuffers=&slot.commands;
    si.waitSemaphoreCount=1; si.pWaitSemaphores=&timeline; si.pWaitDstStageMask=&stage;
    si.pNext=&ti;
    VK_CHECK(vkResetFences(device,1,&slot.done));
    VK_CHECK(vkQueueSubmit(queue,1,&si,slot.done));
    pending=int(index);
}
VkResult Engine::release(){
    VkSemaphoreSignalInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
    info.semaphore=timeline;
    info.value=value;
    auto result=signalHost(device,&info);
    if(result==VK_SUCCESS)pending=-1;
    return result;
}
void Engine::drain(){
    if(pending<0)return;
    auto& slot=slots[pending];
    std::memset(slot.groups.host,0,slot.groups.size);
    VK_CHECK(release());
    wait(slot.done);
}
void Engine::decode(Data data,bool palette,bool intra){
    validate(data,palette,intra,profile);
    std::memcpy(received.host,data.data(),data.size());
    bool sharedLuma=decRef[dec].size>profile.rawSize();
    if(sharedLuma)display=decRef[1-dec];
    if(timeline){
        if(pending<0)enqueue(dec);
        VkDispatchIndirectCommand dims[4]{};
        dims[palette?1:intra?2:0]={profile.tiles,1,1};
        if(!sharedOutput)dims[3]={((profile.area()/16+255)/256),1,1};
        std::memcpy(slots[dec].groups.host,dims,sizeof dims);
        VK_CHECK(release());
        // Pay the next submission while this picture executes. No access
        // to the next frame, including its header, until the next receive.
        enqueue(1-dec);
        wait(slots[dec].done);
        dec=1-dec;
        return;
    }
    begin();
    bind({surface,decRef[dec],decRef[1-dec],received,scratch,display});
    stage(palette?7:(intra?9:4),profile.tiles);
    stage(11,sharedLuma?((profile.area()/16+255)/256):((profile.area()/4+profile.area()/16+255)/256));
    finish();
    dec=1-dec;
}
void Engine::download(std::span<uint8_t> out,bool sender){
    drain();
    if(out.size()!=profile.rawSize())throw std::invalid_argument("Invalid readback size");
    begin();
    VkBufferCopy copy{0,0,profile.rawSize()};
    transferOwnership(cmd,true);
    vkCmdCopyBuffer(cmd,sender?encRef[enc].handle:(sharedOutput?decRef[dec].handle:display.handle),surface.handle,1,&copy);
    transferOwnership(cmd,false);
    finish();
    if(sender||sharedOutput)interleave(Data(surface.host,profile.rawSize()),out);
    else std::memcpy(out.data(),surface.host,profile.rawSize());
}
void interleave(Data input,std::span<uint8_t> out) {
    const size_t area=input.size()/3*2;
    std::memcpy(out.data(),input.data(),area);
    for(size_t i=0;i<area/4;i++){
        out[area+2*i]=input[area+i]; out[area+2*i+1]=input[area+area/4+i];
    }
}
} // namespace vbc2
