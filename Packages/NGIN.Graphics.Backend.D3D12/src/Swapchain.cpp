#include "D3D12Internal.hpp"
#include <NGIN/Graphics/Backend/Win32Hdr.hpp>

namespace NGIN::Graphics::D3D12::Detail
{
    namespace
    {
        class FlipChain final : public NativeSwapchain
        {
        public:
            ~FlipChain() override
            {
                if (!m_presented)
                    return;
                // The submission fence precedes DXGI's queued use of the back
                // buffer. Fence the present queue once, only on retirement.
                if (FAILED(m_queue->Signal(m_retired.Get(), 1)))
                {
                    // There is no safe retirement point on a failed queue.
                    if (SUCCEEDED(m_device->GetDeviceRemovedReason()))
                        m_device->RemoveDevice();
                    return;
                }
                if (FAILED(m_retired->SetEventOnCompletion(1, nullptr)))
                {
                    // Event registration can fail under memory pressure.
                    // Device removal also ends the wait (UINT64_MAX).
                    while (m_retired->GetCompletedValue() == 0)
                        Sleep(1);
                }
            }

            auto Initialize(ID3D12CommandQueue& queue, IDXGIFactory6& factory,
                            const SwapchainDesc& desc) -> Result<void>
            {
                if (desc.window.system != WindowSystem::Win32 || !desc.window.window || !desc.width || !desc.height)
                    return Failure(E_INVALIDARG, "presentation requires a Win32 HWND and nonzero extent");
                auto window = reinterpret_cast<HWND>(desc.window.window);
                if (desc.scRgb)
                    if (auto result = Graphics::Detail::CheckHdrOutput(window); !result) return result;
                m_queue = &queue;
                HRESULT hr = queue.GetDevice(IID_PPV_ARGS(&m_device));
                if (FAILED(hr))
                    return Failure(hr, "GetDevice for presentation");
                hr = m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_retired));
                if (FAILED(hr))
                    return Failure(hr, "CreateFence for swapchain retirement");
                m_image = {desc.width, desc.height, desc.scRgb ? Format::RGBA16Float : Format::RGBA8, "DXGI swapchain image"};
                m_interval = desc.vsync ? 1u : 0u;
                BOOL tearing = FALSE;
                if (!desc.vsync && SUCCEEDED(factory.CheckFeatureSupport(
                    DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))) && tearing)
                    m_presentFlags = DXGI_PRESENT_ALLOW_TEARING;

                DXGI_SWAP_CHAIN_DESC1 info{};
                info.Width = desc.width;
                info.Height = desc.height;
                info.Format = NativeFormat(m_image.format);
                info.SampleDesc.Count = 1;
                info.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT;
                info.BufferCount = static_cast<UINT>(m_images.size());
                info.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                info.Flags = m_presentFlags ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
                ComPtr<IDXGISwapChain1> swapchain;
                hr = factory.CreateSwapChainForHwnd(&queue, window, &info, nullptr, nullptr, &swapchain);
                if (FAILED(hr))
                    return Failure(hr, "CreateSwapChainForHwnd");
                if (FAILED(hr = factory.MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER)))
                    return Failure(hr, "MakeWindowAssociation");
                if (FAILED(hr = swapchain.As(&m_chain)))
                    return Failure(hr, "query IDXGISwapChain3");
                if (desc.scRgb)
                {
                    constexpr auto space = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
                    UINT support{};
                    if (FAILED(hr = m_chain->CheckColorSpaceSupport(space, &support)))
                        return Failure(hr, "CheckColorSpaceSupport for scRGB");
                    if (!(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
                        return Failure(DXGI_ERROR_UNSUPPORTED, "Output cannot present scRGB");
                    if (FAILED(hr = m_chain->SetColorSpace1(space)))
                        return Failure(hr, "SetColorSpace1 for scRGB");
                }

                for (UINT i = 0; i < m_images.size(); ++i)
                {
                    auto& image = m_images[i];
                    if (FAILED(hr = m_chain->GetBuffer(i, IID_PPV_ARGS(&image.object))))
                        return Failure(hr, "GetBuffer");
                    image.desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    image.desc.Width = info.Width;
                    image.desc.Height = info.Height;
                    image.desc.Format = info.Format;
                    SetLabel(image.object.Get(), m_image.label + " " + std::to_string(i));
                }
                return {};
            }

            auto Acquire() -> Result<NativeImage> override
            {
                // A reference to this specific backbuffer travels with
                // the recorded commands until their completion fence retires.
                auto& image = m_images[m_chain->GetCurrentBackBufferIndex()];
                return NativeImage{std::make_unique<Resource>(image), m_image, Access::Present};
            }

            auto Present() -> Result<void> override
            {
                m_presented = true;
                const HRESULT hr = m_chain->Present(m_interval, m_presentFlags);
                if (FAILED(hr))
                    return Failure(hr, "IDXGISwapChain::Present");
                return {};
            }

        private:
            ComPtr<ID3D12Device10> m_device;
            ComPtr<ID3D12CommandQueue> m_queue;
            ComPtr<ID3D12Fence> m_retired;
            bool m_presented = false;
            ComPtr<IDXGISwapChain3> m_chain;
            std::array<Resource, 3> m_images;
            TextureDesc m_image;
            UINT m_interval = 1;
            UINT m_presentFlags = 0;
        };
    }

    auto MakeSwapchain(ID3D12CommandQueue& queue, IDXGIFactory6& factory, const SwapchainDesc& desc)
        -> Result<std::unique_ptr<NativeSwapchain>>
    {
        auto chain = std::make_unique<FlipChain>();
        if (auto result = chain->Initialize(queue, factory, desc); !result)
            return std::unexpected(result.error());
        return chain;
    }
}
