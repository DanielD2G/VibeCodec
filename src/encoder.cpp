#include "vibe.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <nvEncodeAPI.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace vibe {
using Microsoft::WRL::ComPtr;

struct Encoder::Impl {
    ComPtr<ID3D11Texture2D> input;
    HMODULE dll{};
    NV_ENCODE_API_FUNCTION_LIST api{};
    void* session{};
    NV_ENC_REGISTERED_PTR registered{};
    NV_ENC_INPUT_PTR mapped{};
    NV_ENC_OUTPUT_PTR output{};
    bool locked{};
    Settings cfg;
    uint32_t index{};
    std::vector<int8_t> map;
    int bias{};
    NV_ENC_INITIALIZE_PARAMS saved{};
    NV_ENC_CONFIG active{};
    uint32_t average{};
    uint32_t cooldown{};
    uint32_t lastBytes{};

    void check(NVENCSTATUS code, const char* op) {
        if (code == NV_ENC_SUCCESS) return;
        const char* why = session ? api.nvEncGetLastErrorString(session) : nullptr;
        throw std::runtime_error(std::string(op) + " failed (" + std::to_string(code) +
                                 ") " + (why ? why : ""));
    }
    ~Impl() {
        if (locked) api.nvEncUnlockBitstream(session, output);
        if (mapped) api.nvEncUnmapInputResource(session, mapped);
        if (output) api.nvEncDestroyBitstreamBuffer(session, output);
        if (registered) api.nvEncUnregisterResource(session, registered);
        if (session) api.nvEncDestroyEncoder(session);
        if (dll) FreeLibrary(dll);
    }

    void open(ID3D11Texture2D* texture, Settings s) {
        if (!texture || s.width != 3040 || s.height != 1904 || s.fps != 165 ||
            !s.videoKbps || s.videoKbps > 238988)
            throw std::invalid_argument("Invalid encoder settings");
        cfg = s;
        input = texture;
        D3D11_TEXTURE2D_DESC desc{};
        input->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_NV12 || desc.Width != s.width ||
            desc.Height != s.height || desc.ArraySize != 1)
            throw std::invalid_argument("Expected matching NV12 texture");
        ComPtr<ID3D11Device> device;
        input->GetDevice(&device);
        dll = LoadLibraryExW(L"nvEncodeAPI64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) throw std::runtime_error("NVIDIA driver missing");
        auto create = reinterpret_cast<decltype(&NvEncodeAPICreateInstance)>(
            GetProcAddress(dll, "NvEncodeAPICreateInstance"));
        if (!create) throw std::runtime_error("NVENC API unavailable");
        api.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        check(create(&api), "Load NVENC");
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS open{};
        open.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        open.apiVersion = NVENCAPI_VERSION;
        open.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
        open.device = device.Get();
        check(api.nvEncOpenEncodeSessionEx(&open, &session), "Open session");
        NV_ENC_INITIALIZE_PARAMS init{};
        init.version = NV_ENC_INITIALIZE_PARAMS_VER;
        init.encodeGUID = NV_ENC_CODEC_HEVC_GUID;
        init.presetGUID = s.profile == Profile::detail ? NV_ENC_PRESET_P2_GUID : NV_ENC_PRESET_P1_GUID;
        init.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
        init.enablePTD = 1;
        init.encodeWidth = init.darWidth = s.width;
        init.encodeHeight = init.darHeight = s.height;
        init.frameRateNum = s.fps;
        init.frameRateDen = 1;
        init.splitEncodeMode = NV_ENC_SPLIT_TWO_FORCED_MODE;

        NV_ENC_PRESET_CONFIG p{};
        p.version = NV_ENC_PRESET_CONFIG_VER;
        p.presetCfg.version = NV_ENC_CONFIG_VER;
        check(api.nvEncGetEncodePresetConfigEx(session, init.encodeGUID, init.presetGUID,
                                              init.tuningInfo, &p), "P1 ULL");
        auto& config = p.presetCfg;
        init.encodeConfig = &config;
        config.profileGUID = NV_ENC_HEVC_PROFILE_MAIN_GUID;
        config.gopLength = NVENC_INFINITE_GOPLENGTH;
        config.frameIntervalP = 1;
        auto& rc = config.rcParams;
        rc.rateControlMode = NV_ENC_PARAMS_RC_CBR;
        rc.zeroReorderDelay = 1;
        rc.enableLookahead = rc.enableAQ = rc.enableTemporalAQ = 0;
        rc.lowDelayKeyFrameScale = 1;
        rc.multiPass = NV_ENC_MULTI_PASS_DISABLED;
        rc.averageBitRate = s.videoKbps * 1000;
        rc.vbvBufferSize = rc.averageBitRate / s.fps;
        auto& h = config.encodeCodecConfig.hevcConfig;
        h.idrPeriod = NVENC_INFINITE_GOPLENGTH;
        h.repeatSPSPPS = 1;
        h.sliceMode = 3;
        h.sliceModeData = 1;
        h.chromaFormatIDC = 1;
        h.inputBitDepth = h.outputBitDepth = NV_ENC_BIT_DEPTH_8;
        h.numRefL0 = NV_ENC_NUM_REF_FRAMES_1;
        h.maxNumRefFramesInDPB = s.profile == Profile::baseline ? 5 : 1;
        auto& vui = h.hevcVUIParameters;
        vui.videoSignalTypePresentFlag = vui.colourDescriptionPresentFlag = 1;
        vui.videoFormat = NV_ENC_VUI_VIDEO_FORMAT_UNSPECIFIED;
        vui.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
        vui.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
        vui.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;
        if (s.profile != Profile::baseline) {
            rc.qpMapMode = NV_ENC_QP_MAP_DELTA;
            map.resize(((s.width + 31) / 32) * ((s.height + 31) / 32));
        }
        check(api.nvEncInitializeEncoder(session, &init), "Initialize HEVC");
        saved = init;
        active = config;
        saved.encodeConfig = &active;
        NV_ENC_REGISTER_RESOURCE reg{};
        reg.version = NV_ENC_REGISTER_RESOURCE_VER;
        reg.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        reg.resourceToRegister = input.Get();
        reg.width = s.width;
        reg.height = s.height;
        reg.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        reg.bufferUsage = NV_ENC_INPUT_IMAGE;
        check(api.nvEncRegisterResource(session, &reg), "Register NV12");
        registered = reg.registeredResource;
        NV_ENC_CREATE_BITSTREAM_BUFFER b{};
        b.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        check(api.nvEncCreateBitstreamBuffer(session, &b), "Create output");
        output = b.bitstreamBuffer;
    }

    void adapt(uint32_t rate) {
        if (cfg.profile == Profile::baseline) return;
        if (!rate) rate = cfg.fps;
        if (cooldown && rate <= saved.frameRateNum) { --cooldown; return; }
        // Leave room for parity and packet rounding under sustained entropy.
        // Hysteresis keeps normal scene motion from toggling NVENC rate control.
        const uint32_t peak = cfg.videoKbps * 1000;
        auto& rc = active.rcParams;
        auto target = rc.averageBitRate;
        if (average > peak / rate / 8 * 91 / 100) target = peak / 10 * 9;
        if (average < peak / rate / 8 * 67 / 100) target = peak;
        uint32_t vbv = target / rate;
        if (target == peak && index > 6 && average < peak / rate / 8 * 84 / 100)
            vbv += vbv / 3;
        if (rc.averageBitRate == target && rc.vbvBufferSize == vbv && rate == saved.frameRateNum) return;
        saved.frameRateNum = rate;
        rc.averageBitRate = rc.maxBitRate = target;
        rc.vbvBufferSize = vbv;
        NV_ENC_RECONFIGURE_PARAMS change{};
        change.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        change.reInitEncodeParams = saved;
        check(api.nvEncReconfigureEncoder(session, &change), "Change rate");
        cooldown = cfg.fps / 4;
    }

    Frame encode(bool force, uint32_t rate) {
        if (rate && (rate < 120 || rate > cfg.fps))
            throw std::invalid_argument("Invalid VBC1 rate hint");
        if (locked) {
            check(api.nvEncUnlockBitstream(session, output), "Unlock");
            locked = false;
        }
        adapt(rate);
        NV_ENC_MAP_INPUT_RESOURCE m{};
        m.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
        m.registeredResource = registered;
        check(api.nvEncMapInputResource(session, &m), "Map");
        mapped = m.mappedResource;
        NV_ENC_PIC_PARAMS pic{};
        pic.version = NV_ENC_PIC_PARAMS_VER;
        pic.inputWidth = cfg.width;
        pic.inputHeight = cfg.height;
        pic.inputBuffer = mapped;
        pic.bufferFmt = m.mappedBufferFmt;
        pic.outputBitstream = output;
        pic.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
        pic.inputTimeStamp = pic.frameIdx = index++;
        if (force) pic.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR;
        if (!map.empty()) {
            if (force) bias = 0;
            int delta = bias;
            if (force && lastBytes > 2 * (cfg.videoKbps * 1000 / cfg.fps / 8))
                delta = 3;
            std::fill(map.begin(), map.end(), static_cast<int8_t>(delta));
            pic.qpDeltaMap = map.data();
            pic.qpDeltaMapSize = static_cast<uint32_t>(map.size());
        }
        check(api.nvEncEncodePicture(session, &pic), "Encode");
        NV_ENC_LOCK_BITSTREAM b{};
        b.version = NV_ENC_LOCK_BITSTREAM_VER;
        b.outputBitstream = output;
        check(api.nvEncLockBitstream(session, &b), "Lock");
        locked = true;
        check(api.nvEncUnmapInputResource(session, mapped), "Unmap");
        mapped = nullptr;
        auto bytes = b.bitstreamSizeInBytes;
        lastBytes = bytes;
        auto budget = cfg.videoKbps * 1000 / cfg.fps / 8;
        average = (average * 7 + std::min(bytes, budget * 2)) / 8;
        if (bytes < budget / 2 && b.frameAvgQP > 10) bias = std::max(-6, bias - 1);
        if (bytes > budget * 4 / 5 || b.frameAvgQP < 6) bias = std::min(0, bias + 2);
        return {{static_cast<const uint8_t*>(b.bitstreamBufferPtr), bytes},
                b.frameAvgQP, b.pictureType == NV_ENC_PIC_TYPE_IDR};
    }
};
Encoder::Encoder(ID3D11Texture2D* input, Settings cfg) : impl(std::make_unique<Impl>()) {
    impl->open(input, cfg);
}
Encoder::~Encoder() = default;
Frame Encoder::encode(bool force, uint32_t rate) { return impl->encode(force, rate); }
} // namespace vibe
