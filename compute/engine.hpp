#pragma once
#ifdef __ANDROID__
#include <android/hardware_buffer.h>
#endif
#include <vulkan/vulkan.h>
#include "profile.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace vbc2 {
// Paired motion is bounded by 128 pixels in either direction. This is
// smaller than either reference dimension, including on chroma planes.
constexpr int maxPairedMotion=128*8;
constexpr size_t width=3040, height=1904, area=width*height, rawSize=area*3/2;
constexpr uint32_t tiles=95*60, prefix=4+2*tiles, maxWords=28500;
constexpr size_t capacity=(prefix+maxWords)*4;
constexpr uint32_t palettePrefix=4+tiles, paletteCapacity=168800;
constexpr uint32_t intraPrefix=4+3*tiles,intraCapacity=360000;
using Data=std::span<const uint8_t>;
struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
    uint8_t* host{};
    size_t size{};
};
class Engine {
    const Profile profile;
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice device{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkQueue queue{};
    uint32_t family{};
    VkFence fence{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkDescriptorPool descriptors{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorSet set{};
    VkPipelineLayout layout{};
    std::array<VkPipeline,12> pipes{};
    std::vector<Buffer> owned;
    std::array<Buffer,2> encRef{},decRef{};
    Buffer packet{},readback{},received{},scratch{},surface{},work{},display{};
    unsigned enc{},dec{};
    struct Slot {
        VkCommandBuffer commands{};
        VkDescriptorSet descriptors{};
        VkFence done{};
        Buffer groups{};
    };
    std::array<Slot,2> slots{};
    VkSemaphore timeline{};
    PFN_vkSignalSemaphore signalHost{};
    uint64_t value{};
    int pending=-1;
    Buffer allocate(size_t n,VkMemoryPropertyFlags flags,VkBufferUsageFlags extra=0);
    bool sharedOutput=false;
#ifdef __ANDROID__
    AHardwareBuffer* outputBuffers[2]{};
    Buffer importOutput(AHardwareBuffer* outputBuffer);
#endif
    void transferOwnership(VkCommandBuffer target,bool acquire);
    void recordReceiver(unsigned index);
    void enqueue(unsigned index);
    VkResult release();
    void drain();
    void wait(VkFence completion);
    void begin();
    void finish();
    void barrier(VkPipelineStageFlags src, VkAccessFlags writes, VkPipelineStageFlags dst, VkAccessFlags reads);
    void bind(const std::array<Buffer,6>& b,VkCommandBuffer target,VkDescriptorSet targetSet);
    void bind(const std::array<Buffer,6>& b){bind(b,cmd,set);}
    void stage(unsigned pass,uint32_t count);
public:
    Engine()=default;
    explicit Engine(Profile p):profile(p){}
    const Profile& config() const {return profile;}
    Engine(const Engine&)=delete;
    ~Engine();
    void open(const std::filesystem::path& shaderPath,bool receiveOnly=false);
#ifdef __ANDROID__
    // Borrowed GPU_DATA_BUFFER BLOBs. Keep both alive through destruction.
    // Complete the GL read before calling receive() or download() again.
    void openFront(const std::filesystem::path& shaders,AHardwareBuffer* first,AHardwareBuffer* second);
#endif
    Buffer upload(Data nv12);
    void update(Buffer frame,Data nv12);
    unsigned planarIndex() const {return dec;}
    VkBuffer outputNV12() const {return display.handle;}
    Data encode(Buffer input,uint32_t intraBytes=0);
    Data palette(Buffer input);
    void decode(Data bytes,bool palette=false,bool intra=false);
    void download(std::span<uint8_t> nv12,bool sender=false);
    static void validate(Data bytes,bool palette=false,bool intra=false,const Profile& profile=Profile{});
};
void interleave(Data i420,std::span<uint8_t> nv12);
} // namespace vbc2
