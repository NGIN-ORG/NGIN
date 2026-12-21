#include "D3D12Internal.hpp"

#include <cstring>
#include <type_traits>

namespace NGIN::Graphics::D3D12::Detail
{
    namespace
    {
        // The native library verifies every PSO description on lookup. These
        // stable names select a candidate without hashing pointers or padding.
        constexpr UINT64 Seed = 14695981039346656037ull;
        auto Hash(std::span<const std::byte> bytes, UINT64 hash = Seed) -> UINT64
        {
            for (auto byte : bytes)
                hash = (hash ^ std::to_integer<UINT64>(byte)) * 1099511628211ull;
            return hash;
        }

        auto PipelineKey(const PipelineDesc& desc) -> UINT64
        {
            UINT64 hash = Seed;
            const auto append = [&](const auto& value) {
                hash = Hash(std::as_bytes(std::span(&value, 1)), hash);
            };
            for (const auto shader : {desc.compute, desc.vertex, desc.fragment})
            {
                append(shader.size());
                hash = Hash(shader, hash);
            }
            append(desc.colorFormat);
            append(desc.premultipliedAlpha);
            append(desc.depth);
            for (const auto& binding : desc.bindings)
            {
                append(binding.slot);
                append(binding.type);
                append(binding.stride);
                append(binding.count);
            }
            return hash;
        }

        // Serialized keys allow cache misses without issuing a failing
        // Load*Pipeline call. The checksum catches truncated or damaged files.
        struct CacheHeader
        {
            UINT64 magic;
            UINT64 count;
            UINT64 checksum;
        };
        constexpr UINT64 CacheMagic = 0x4e47494e44583101ull;

        auto CreateLayout(ID3D12Device& device, std::span<const BindingLayout> bindings, Pipeline& pipeline)
            -> Result<void>
        {
            // One root argument per public binding. Structured buffers are
            // addressed directly. Textures and samplers require descriptors.
            std::vector<D3D12_ROOT_PARAMETER> parameters(bindings.size());
            std::vector<D3D12_DESCRIPTOR_RANGE> ranges(bindings.size());
            UINT cost = 0;
            for (std::size_t i = 0; i < bindings.size(); ++i)
            {
                const auto& binding = bindings[i];
                auto& parameter = parameters[i];
                parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                if (binding.type == BindingType::ReadBuffer || binding.type == BindingType::WriteBuffer)
                {
                    if (!pipeline.compute)
                        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
                    parameter.ParameterType = binding.type == BindingType::ReadBuffer
                        ? D3D12_ROOT_PARAMETER_TYPE_SRV : D3D12_ROOT_PARAMETER_TYPE_UAV;
                    parameter.Descriptor = {binding.slot, 0};
                    cost += 2;
                }
                else
                {
                    if (!pipeline.compute)
                        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    const bool sampler = binding.type == BindingType::Sampler;
                    if (sampler)
                        ++pipeline.samplerCount;
                    else
                        pipeline.textureCount += binding.count;
                    ranges[i] = {sampler ? D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER : D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                                 binding.count, binding.slot, 0, 0};
                    parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                    parameter.DescriptorTable = {1, &ranges[i]};
                    ++cost;
                }
            }
            if (cost > D3D12_MAX_ROOT_COST)
                return Failure(DXGI_ERROR_UNSUPPORTED, "binding layout exceeds D3D12 root signature capacity");

            D3D12_ROOT_SIGNATURE_DESC desc{};
            desc.NumParameters = static_cast<UINT>(parameters.size());
            desc.pParameters = parameters.data();
            if (!pipeline.compute)
                desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
            ComPtr<ID3DBlob> serialized, diagnostic;
            HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &diagnostic);
            if (FAILED(hr))
            {
                std::string message = "D3D12SerializeRootSignature";
                if (diagnostic)
                    message.append(": ").append(static_cast<const char*>(diagnostic->GetBufferPointer()),
                                                diagnostic->GetBufferSize());
                return Failure(hr, std::move(message));
            }
            hr = device.CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
                                            IID_PPV_ARGS(&pipeline.root));
            if (FAILED(hr))
                return Failure(hr, "CreateRootSignature");
            return {};
        }
    }

    auto PipelineCacheStore::Initialize(ID3D12Device10& device, std::span<const std::byte> data) -> Result<bool>
    {
        D3D12_FEATURE_DATA_SHADER_CACHE support{};
        if (FAILED(device.CheckFeatureSupport(D3D12_FEATURE_SHADER_CACHE, &support, sizeof(support))) ||
            !(support.SupportFlags & D3D12_SHADER_CACHE_SUPPORT_LIBRARY))
            return false;

        if (data.size() >= sizeof(CacheHeader))
        {
            CacheHeader header{};
            std::memcpy(&header, data.data(), sizeof(header));
            auto payload = data.subspan(sizeof(header));
            if (header.magic == CacheMagic && header.count <= payload.size() / sizeof(UINT64) &&
                header.checksum == Hash(payload, Seed ^ header.count))
            {
                const auto keys = payload.first(static_cast<std::size_t>(header.count) * sizeof(UINT64));
                const auto blob = payload.subspan(keys.size());
                m_blob.assign(blob.begin(), blob.end());
                const HRESULT hr = blob.empty() ? E_INVALIDARG : device.CreatePipelineLibrary(
                    m_blob.data(), m_blob.size(), IID_PPV_ARGS(&m_library));
                if (SUCCEEDED(hr))
                {
                    for (std::size_t i = 0; i < keys.size(); i += sizeof(UINT64))
                    {
                        UINT64 key;
                        std::memcpy(&key, keys.data() + i, sizeof(key));
                        m_keys.insert(key);
                    }
                    return true;
                }
                // A stale library is a recoverable cache miss. Surface any
                // other failure, especially device loss or memory pressure.
                if (hr != E_INVALIDARG && hr != D3D12_ERROR_DRIVER_VERSION_MISMATCH &&
                    hr != D3D12_ERROR_ADAPTER_NOT_FOUND && hr != DXGI_ERROR_UNSUPPORTED)
                    return Failure(hr, "Restore pipeline library");
                m_blob.clear();
            }
        }
        const HRESULT hr = device.CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&m_library));
        if (hr == DXGI_ERROR_UNSUPPORTED)
            return false;
        if (FAILED(hr))
            return Failure(hr, "CreatePipelineLibrary");
        return false;
    }

    auto PipelineCacheStore::Export() -> Result<std::vector<std::byte>>
    {
        if (!m_library)
            return Failure(DXGI_ERROR_UNSUPPORTED, "native pipeline libraries unavailable");
        const std::lock_guard lock(m_mutex);
        const auto size = m_library->GetSerializedSize();
        std::vector<std::byte> data(sizeof(CacheHeader) + sizeof(UINT64) * m_keys.size() + size);
        auto* next = data.data() + sizeof(CacheHeader);
        for (auto key : m_keys)
        {
            std::memcpy(next, &key, sizeof(key));
            next += sizeof(key);
        }
        if (const HRESULT hr = m_library->Serialize(next, size); FAILED(hr))
            return Failure(hr, "Serialize pipeline library");
        const CacheHeader header{CacheMagic, m_keys.size(),
            Hash(std::span(data).subspan(sizeof(CacheHeader)), Seed ^ m_keys.size())};
        std::memcpy(data.data(), &header, sizeof(header));
        return data;
    }

    auto PipelineCacheStore::Create(ID3D12Device& device, const PipelineDesc& desc) -> Result<NativePtr>
    {
        auto pipeline = std::make_unique<Pipeline>();
        pipeline->compute = !desc.compute.empty();
        if (auto result = CreateLayout(device, desc.bindings, *pipeline); !result)
            return std::unexpected(result.error());

        const UINT64 key = m_library ? PipelineKey(desc) : 0;
        const auto name = std::to_wstring(key);
        const auto loadOrCreate = [&](const auto& state) -> HRESULT
        {
            constexpr bool compute = std::is_same_v<std::decay_t<decltype(state)>, D3D12_COMPUTE_PIPELINE_STATE_DESC>;
            if (m_library)
            {
                // Concurrent loads of the same PSO must be synchronized.
                const std::lock_guard lock(m_mutex);
                if (m_keys.contains(key))
                {
                    HRESULT hr;
                    if constexpr (compute)
                        hr = m_library->LoadComputePipeline(name.c_str(), &state, IID_PPV_ARGS(&pipeline->state));
                    else
                        hr = m_library->LoadGraphicsPipeline(name.c_str(), &state, IID_PPV_ARGS(&pipeline->state));
                    if (hr != E_INVALIDARG)
                        return hr;
                }
            }

            // Compile misses outside the library lock.
            HRESULT hr;
            if constexpr (compute)
                hr = device.CreateComputePipelineState(&state, IID_PPV_ARGS(&pipeline->state));
            else
                hr = device.CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&pipeline->state));
            if (SUCCEEDED(hr) && m_library)
            {
                const std::lock_guard lock(m_mutex);
                if (!m_keys.contains(key))
                {
                    hr = m_library->StorePipeline(name.c_str(), pipeline->state.Get());
                    if (SUCCEEDED(hr))
                        m_keys.insert(key);
                }
            }
            return hr;
        };

        if (pipeline->compute)
        {
            D3D12_COMPUTE_PIPELINE_STATE_DESC state{};
            state.pRootSignature = pipeline->root.Get();
            state.CS = {desc.compute.data(), desc.compute.size()};
            const HRESULT hr = loadOrCreate(state);
            if (FAILED(hr))
                return Failure(hr, "CreateComputePipelineState " + desc.label);
        }
        else
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
            state.pRootSignature = pipeline->root.Get();
            state.VS = {desc.vertex.data(), desc.vertex.size()};
            state.PS = {desc.fragment.data(), desc.fragment.size()};
            state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            state.RasterizerState.DepthClipEnable = TRUE;
            state.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            if (desc.depth != DepthMode::Disabled)
            {
                state.DSVFormat = DXGI_FORMAT_D32_FLOAT;
                state.DepthStencilState.DepthEnable = TRUE;
                state.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                state.DepthStencilState.DepthFunc = desc.depth == DepthMode::GreaterEqual
                    ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS_EQUAL;
            }
            state.SampleDesc.Count = 1;
            state.SampleMask = UINT_MAX;
            state.NumRenderTargets = desc.colorFormat == Format::NoColor ? 0u : 1u;
            state.RTVFormats[0] = NativeFormat(desc.colorFormat);
            auto& target = state.BlendState.RenderTarget[0];
            target.BlendEnable = desc.premultipliedAlpha;
            target.SrcBlend = target.SrcBlendAlpha = D3D12_BLEND_ONE;
            target.DestBlend = target.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            target.BlendOp = target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            target.LogicOp = D3D12_LOGIC_OP_NOOP;
            target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

            const HRESULT hr = loadOrCreate(state);
            if (FAILED(hr))
                return Failure(hr, "CreateGraphicsPipelineState " + desc.label);
        }
        SetLabel(pipeline->state.Get(), desc.label);
        return pipeline;
    }
}
