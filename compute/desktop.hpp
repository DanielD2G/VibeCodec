#pragma once
#include "../src/device.hpp"
#include <d3dcompiler.h>

namespace cast {
namespace {
// Optional local mirror. Capture the primary NVIDIA output. The shader fits
// the desktop without stretching and emits limited-range BT.709 NV12.
class Desktop {
    GPU dx;
    ComPtr<IDXGIOutputDuplication> capture;
    Texture image;
    ComPtr<ID3D11ShaderResourceView> input;
    ComPtr<ID3D11Buffer> nv12,staging;
    ComPtr<ID3D11UnorderedAccessView> output;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11SamplerState> linear;
    bool valid=false;

    static constexpr char code[]=R"(
Texture2D<float4> src:register(t0);
RWByteAddressBuffer dst:register(u0);
SamplerState bilinear:register(s0);
float3 get(float2 xy,float2 scale){
    float2 uv=((xy+0.5)/float2(3040,1904)-0.5)*scale+0.5;
    return any(uv<0)||any(uv>1)?float3(0,0,0):src.SampleLevel(bilinear,uv,0).rgb;
}
uint luma(float3 c){
    return (uint)round(16+219*dot(c,float3(0.2126,0.7152,0.0722)));
}
uint uv(float3 c){
    float y=dot(c,float3(0.2126,0.7152,0.0722));
    uint2 q=(uint2)round(128+224*(c.br-y)/float2(1.8556,1.5748));
    return q.x|(q.y<<8);
}
[numthreads(8,8,1)]
void main(uint3 idx:SV_DispatchThreadID){
    uint w,h;src.GetDimensions(w,h);
    float ratio=float(w)*1904/(float(h)*3040);
    float2 scale=max(1.0,float2(1/ratio,ratio));
    uint2 p=idx.xy*uint2(4,2);
    uint a=0,b=0,chroma=0;
    [unroll]for(uint j=0;j<2;j++){
        float2 xy=p+uint2(2*j,0);
        float3 c0=get(xy,scale),c1=get(xy+float2(1,0),scale);
        float3 c2=get(xy+float2(0,1),scale),c3=get(xy+float2(1,1),scale);
        a|=(luma(c0)|(luma(c1)<<8))<<(16*j);
        b|=(luma(c2)|(luma(c3)<<8))<<(16*j);
        chroma|=uv((c0+c1+c2+c3)*0.25)<<(16*j);
    }
    dst.Store(p.y*3040+p.x,a);
    dst.Store((p.y+1)*3040+p.x,b);
    dst.Store((1904+idx.y)*3040+p.x,chroma);
})";
public:
    Desktop(){
        ComPtr<IDXGIDevice> gpu;
        ComPtr<IDXGIAdapter> adapter;
        check(dx.device.As(&gpu),"DXGI device");
        check(gpu->GetAdapter(&adapter),"Adapter");
        for(unsigned i=0;;i++){
            ComPtr<IDXGIOutput> out;
            if(adapter->EnumOutputs(i,&out)!=S_OK)break;
            DXGI_OUTPUT_DESC desc{};
            check(out->GetDesc(&desc),"Output");
            if(!desc.AttachedToDesktop||desc.DesktopCoordinates.left||desc.DesktopCoordinates.top)continue;
            if(desc.Rotation!=DXGI_MODE_ROTATION_IDENTITY)throw std::runtime_error("Rotated desktop");
            ComPtr<IDXGIOutput1> out1;
            check(out.As(&out1),"DXGI 1.2");
            check(out1->DuplicateOutput(dx.device.Get(),&capture),"Duplicate primary output");
            break;
        }
        if(!capture)throw std::runtime_error("No primary NVIDIA desktop");
        DXGI_OUTDUPL_DESC mode{};
        capture->GetDesc(&mode);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=mode.ModeDesc.Width; d.Height=mode.ModeDesc.Height;
        d.Format=mode.ModeDesc.Format;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        check(dx.device->CreateTexture2D(&d,nullptr,&image),"Desktop texture");
        check(dx.device->CreateShaderResourceView(image.Get(),nullptr,&input),"Desktop SRV");
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=vbc2::rawSize;
        b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        check(dx.device->CreateBuffer(&b,nullptr,&nv12),"NV12 output");
        D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R32_TYPELESS;
        view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        view.Buffer.NumElements=b.ByteWidth/4;
        view.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
        check(dx.device->CreateUnorderedAccessView(nv12.Get(),&view,&output),"NV12 UAV");
        b.BindFlags=b.MiscFlags=0; b.Usage=D3D11_USAGE_STAGING; b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(dx.device->CreateBuffer(&b,nullptr,&staging),"Desktop transfer buffer");
        D3D11_SAMPLER_DESC sample{};
        sample.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sample.AddressU=sample.AddressV=sample.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sample.MaxAnisotropy=1;sample.ComparisonFunc=D3D11_COMPARISON_NEVER;
        check(dx.device->CreateSamplerState(&sample,&linear),"Bilinear filter");
        ComPtr<ID3DBlob> binary,errors;
        auto result=D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"main","cs_5_0",
                               D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&binary,&errors);
        if(FAILED(result)&&errors)std::cerr<<static_cast<char*>(errors->GetBufferPointer());
        check(result,"Color conversion shader");
        check(dx.device->CreateComputeShader(binary->GetBufferPointer(),binary->GetBufferSize(),nullptr,&shader),"Create shader");
        dx.context->CSSetShader(shader.Get(),nullptr,0);
        dx.context->CSSetShaderResources(0,1,input.GetAddressOf());
        dx.context->CSSetSamplers(0,1,linear.GetAddressOf());
        dx.context->CSSetUnorderedAccessViews(0,1,output.GetAddressOf(),nullptr);
    }
    bool sample(Engine& vk,Buffer slot){
        ComPtr<IDXGIResource> source;
        DXGI_OUTDUPL_FRAME_INFO info{};
        HRESULT hr=capture->AcquireNextFrame(valid?0:1000,&info,&source);
        if(hr==DXGI_ERROR_WAIT_TIMEOUT && valid)return false;
        check(hr,"Acquire desktop");
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(source.As(&texture))){
            capture->ReleaseFrame();
            throw std::runtime_error("No BGRA desktop");
        }
        dx.context->CopyResource(image.Get(),texture.Get());
        check(capture->ReleaseFrame(),"Release desktop");
        dx.context->Dispatch(95,119,1);
        dx.context->CopyResource(staging.Get(),nv12.Get());
        dx.context->Flush();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        auto until=now()+50000000;
        do{
            hr=dx.context->Map(staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(hr!=DXGI_ERROR_WAS_STILL_DRAWING)break;
            YieldProcessor();
        }while(now()<until);
        check(hr,"Desktop transfer timeout");
        vk.update(slot,Data(static_cast<uint8_t*>(mapped.pData),rawSize));
        dx.context->Unmap(staging.Get(),0);
        valid=true;
        return true;
    }
};
} // namespace
} // namespace cast
