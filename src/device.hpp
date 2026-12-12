#pragma once
#include "vbc.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <io.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using Texture = ComPtr<ID3D11Texture2D>;

class Pacer {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 2 /* high resolution */, TIMER_ALL_ACCESS);
public:
    ~Pacer() { if (timer) CloseHandle(timer); }
    void wait(Clock::time_point target) {
        if (!timer) throw std::runtime_error("High-resolution timer unavailable");
        LARGE_INTEGER delay;
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(target - Clock::now()).count();
        if (ns < 100) return;
        delay.QuadPart = -(ns / 100);
        if (!SetWaitableTimer(timer, &delay, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(timer, 100) != WAIT_OBJECT_0)
            throw std::runtime_error("Pacing timeout");
    }
};
void check(HRESULT hr, const char* message) {
    if (FAILED(hr)) throw std::runtime_error(message);
}
struct GPU {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    GPU() {
        ComPtr<IDXGIFactory1> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "DXGI unavailable");
        for (UINT i = 0;; i++) {
            ComPtr<IDXGIAdapter1> adapter;
            HRESULT hr = factory->EnumAdapters1(i, &adapter);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            check(hr, "Enumerate adapters");
            DXGI_ADAPTER_DESC1 info{};
            check(adapter->GetDesc1(&info), "Adapter");
            if (info.VendorId != 0x10de) continue;
            check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                                    nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context),
                  "D3D11 initialization");
            return;
        }
        throw std::runtime_error("No NVIDIA GPU");
    }
    Texture texture(vibe::Settings s, const void* data = nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = s.width;
        d.Height = s.height;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_NV12;
        d.Usage = D3D11_USAGE_DEFAULT;
        D3D11_SUBRESOURCE_DATA pixels{data, s.width, 0};
        Texture tex;
        check(device->CreateTexture2D(&d, data ? &pixels : nullptr, &tex), "NV12 texture");
        return tex;
    }
};
} // namespace
