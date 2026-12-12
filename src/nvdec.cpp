#include "vbc.hpp"
#include <windows.h>
#define FFNV_LOAD_FUNC(path) LoadLibraryExA(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)
#define FFNV_SYM_FUNC(lib, sym) GetProcAddress((lib), (sym))
#define FFNV_FREE_FUNC(lib) FreeLibrary(lib)
#include <dynlink_loader.h>
#include <string>

namespace vibe {
static void check(CUresult status, const char* what) {
    if (status != CUDA_SUCCESS)
        throw std::runtime_error(std::string(what) + ": CUDA " + std::to_string(status));
}

// The VBC1 profile is progressive IP only. Parse and map the same picture before
// returning, so throughput from multiple queued pictures cannot hide latency.
struct Decoder::Impl {
    CudaFunctions* cu{};
    CuvidFunctions* api{};
    CUcontext ctx{};
    CUvideoparser parser{};
    CUvideodecoder decoder{};
    unsigned long long surface{};
    unsigned pitch{};
    int picture{-1};

    ~Impl() {
        if (surface) api->cuvidUnmapVideoFrame(decoder, surface);
        if (parser) api->cuvidDestroyVideoParser(parser);
        if (decoder) api->cuvidDestroyDecoder(decoder);
        if (ctx) cu->cuCtxDestroy(ctx);
        if (api) cuvid_free_functions(&api);
        if (cu) cuda_free_functions(&cu);
    }

    static int CUDAAPI sequence(void* self, CUVIDEOFORMAT* f) {
        auto& d = *static_cast<Impl*>(self);
        if (f->coded_width != 3040 || f->coded_height != 1920 ||
            f->display_area.right != 3040 || f->display_area.bottom != 1904 ||
            f->display_area.left != 0 || f->display_area.top != 0 ||
            f->chroma_format != cudaVideoChromaFormat_420 || f->bit_depth_luma_minus8 ||
            f->min_num_decode_surfaces > 12 || !f->progressive_sequence) return 0;
        if (d.decoder) return 12;
        CUVIDDECODECREATEINFO info{};
        info.CodecType = cudaVideoCodec_HEVC;
        info.ChromaFormat = f->chroma_format;
        info.ulWidth = info.ulTargetWidth = f->coded_width;
        info.ulHeight = f->coded_height;
        info.ulTargetHeight = 1904;
        info.display_area.right = 3040;
        info.display_area.bottom = 1904;
        info.ulNumDecodeSurfaces = 12;
        info.ulNumOutputSurfaces = 1;
        info.DeinterlaceMode = cudaVideoDeinterlaceMode_Weave;
        info.OutputFormat = cudaVideoSurfaceFormat_NV12;
        return d.api->cuvidCreateDecoder(&d.decoder, &info) == CUDA_SUCCESS ? 12 : 0;
    }
    static int CUDAAPI submit(void* self, CUVIDPICPARAMS* p) {
        auto& d = *static_cast<Impl*>(self);
        if (d.picture >= 0 || !d.decoder) return 0;
        d.picture = p->CurrPicIdx;
        return d.api->cuvidDecodePicture(d.decoder, p) == CUDA_SUCCESS;
    }

    void open() {
        if (cuda_load_functions(&cu, nullptr) || cuvid_load_functions(&api, nullptr))
            throw std::runtime_error("Missing CUDA/NVDEC driver");
        check(cu->cuInit(0), "init");
        CUdevice gpu;
        check(cu->cuDeviceGet(&gpu, 0), "device");
        check(cu->cuCtxCreate(&ctx, 0, gpu), "context");
        CUVIDPARSERPARAMS p{};
        p.CodecType = cudaVideoCodec_HEVC;
        p.ulMaxNumDecodeSurfaces = 12;
        p.ulMaxDisplayDelay = 0;
        p.pUserData = this;
        p.pfnSequenceCallback = sequence;
        p.pfnDecodePicture = submit;
        check(api->cuvidCreateVideoParser(&parser, &p), "parser");
    }

    void decode(vibe::Bytes au) {
        if (au.empty()) {
            if (!surface) throw std::runtime_error("No previous surface");
            return;
        }
        if (surface) {
            check(api->cuvidUnmapVideoFrame(decoder, surface), "unmap");
            surface = 0;
        }
        picture = -1;
        CUVIDSOURCEDATAPACKET packet{};
        packet.flags = CUVID_PKT_ENDOFPICTURE;
        packet.payload = au.data();
        packet.payload_size = static_cast<unsigned long>(au.size());
        check(api->cuvidParseVideoData(parser, &packet), "parse");
        if (picture < 0) throw std::runtime_error("Input did not produce one picture, bytes " + std::to_string(au.size()));
        CUVIDPROCPARAMS params{};
        params.progressive_frame = 1;
        check(api->cuvidMapVideoFrame(decoder, picture, &surface, &pitch, &params), "map");
        CUVIDGETDECODESTATUS status{};
        check(api->cuvidGetDecodeStatus(decoder, picture, &status), "status");
        if (status.decodeStatus != cuvidDecodeStatus_Success)
            throw std::runtime_error("NVDEC reported a bad frame");
    }
};

Decoder::Decoder() : impl(std::make_unique<Impl>()) { impl->open(); }
Decoder::~Decoder() = default;
Surface Decoder::decode(Bytes au) {
    impl->decode(au);
    return {impl->surface, impl->pitch};
}
} // namespace vibe
