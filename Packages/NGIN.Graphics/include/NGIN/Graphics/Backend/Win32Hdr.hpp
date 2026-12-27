#pragma once

#include <NGIN/Graphics/Types.hpp>
#include <dxgi1_6.h>
#include <wrl/client.h>

namespace NGIN::Graphics::Detail
{
    // Surface format availability alone does not establish that the current desktop is in HDR.
    // Query a fresh DXGI snapshot each time a chain is created, including after monitor changes.
    inline auto CheckHdrOutput(HWND window) -> Result<void>
    {
        using Microsoft::WRL::ComPtr;
        const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
        if (!monitor) return std::unexpected(Error{ErrorCode::Unsupported, "Window has no active HDR output"});
        ComPtr<IDXGIFactory1> factory;
        auto hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) return std::unexpected(Error{ErrorCode::BackendFailure, "Cannot query output adapters", hr});
        for (UINT i = 0;; ++i)
        {
            ComPtr<IDXGIAdapter1> adapter;
            hr = factory->EnumAdapters1(i, &adapter);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(hr)) return std::unexpected(Error{ErrorCode::BackendFailure, "EnumAdapters1", hr});
            for (UINT j = 0;; ++j)
            {
                ComPtr<IDXGIOutput> output;
                hr = adapter->EnumOutputs(j, &output);
                if (hr == DXGI_ERROR_NOT_FOUND) break;
                if (FAILED(hr)) return std::unexpected(Error{ErrorCode::BackendFailure, "EnumOutputs", hr});
                ComPtr<IDXGIOutput6> advanced;
                DXGI_OUTPUT_DESC1 desc{};
                if (FAILED(output.As(&advanced)) || FAILED(advanced->GetDesc1(&desc)) || desc.Monitor != monitor)
                    continue;
                if (desc.AttachedToDesktop && desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
                    return {};
                return std::unexpected(Error{ErrorCode::Unsupported, "HDR is inactive on this window's display"});
            }
        }
        return std::unexpected(Error{ErrorCode::Unsupported, "No HDR information for this window's display"});
    }
}
