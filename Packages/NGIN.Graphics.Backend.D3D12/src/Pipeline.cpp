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
            for (const auto shader : {desc.compute, desc.vertex, desc.fragment, desc.mesh, desc.task})
            {
                append(shader.size());
                hash = Hash(shader, hash);
            }
            append(desc.colorFormat);
            append(desc.premultipliedAlpha);
            append(desc.depth);
            append(desc.depthReadOnly);
            append(desc.additionalColors.size());
            for (const auto& target : desc.additionalColors)
            {
                append(target.format);
                append(target.premultipliedAlpha);
            }
            for (const auto& binding : desc.bindings)
            {
                append(binding.slot);
                append(binding.type);
                append(binding.stride);
                append(binding.count);
                append(binding.storageFormat);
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

        // D3D12 expects each tag and value pair as one pointer-aligned subobject.
        template<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Kind, class T>
        struct alignas(void*) Subobject
        {
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE kind = Kind;
            T value{};
        };

        struct MeshState
        {
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, ID3D12RootSignature*> root;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, D3D12_SHADER_BYTECODE> task;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, D3D12_SHADER_BYTECODE> mesh;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE> pixel;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, D3D12_RASTERIZER_DESC> raster;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, D3D12_BLEND_DESC> blend;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, D3D12_DEPTH_STENCIL_DESC> depth;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, DXGI_FORMAT> depthFormat;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY> targets;
            Subobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE> topology;
        };

        auto CreateLayout(ID3D12Device& device, std::span<const BindingLayout> bindings, Pipeline& pipeline, bool mesh)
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
                if (binding.type == BindingType::ReadBuffer || binding.type == BindingType::WriteBuffer ||
                    binding.type == BindingType::AccelerationStructure)
                {
                    if (!pipeline.compute && !mesh)
                        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
                    parameter.ParameterType = binding.type == BindingType::WriteBuffer
                        ? D3D12_ROOT_PARAMETER_TYPE_UAV : D3D12_ROOT_PARAMETER_TYPE_SRV;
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
                    ranges[i] = {sampler ? D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER :
                                 binding.type == BindingType::StorageTexture ? D3D12_DESCRIPTOR_RANGE_TYPE_UAV :
                                                                             D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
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
            if (!pipeline.compute && !mesh)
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

    auto PipelineCacheStore::Create(ID3D12Device10& device, const PipelineDesc& desc) -> Result<NativePtr>
    {
        auto pipeline = std::make_unique<Pipeline>();
        pipeline->compute = !desc.compute.empty();
        if (auto result = CreateLayout(device, desc.bindings, *pipeline, !desc.mesh.empty()); !result)
            return std::unexpected(result.error());

        const UINT64 key = m_library ? PipelineKey(desc) : 0;
        const auto name = std::to_wstring(key);
        const auto loadOrCreate = [&](const auto& state) -> HRESULT
        {
            constexpr bool compute = std::is_same_v<std::decay_t<decltype(state)>, D3D12_COMPUTE_PIPELINE_STATE_DESC>;
            constexpr bool mesh = std::is_same_v<std::decay_t<decltype(state)>, D3D12_PIPELINE_STATE_STREAM_DESC>;
            if (m_library)
            {
                // Concurrent loads of the same PSO must be synchronized.
                const std::lock_guard lock(m_mutex);
                if (m_keys.contains(key))
                {
                    HRESULT hr;
                    if constexpr (compute)
                        hr = m_library->LoadComputePipeline(name.c_str(), &state, IID_PPV_ARGS(&pipeline->state));
                    else if constexpr (mesh)
                        hr = m_library->LoadPipeline(name.c_str(), &state, IID_PPV_ARGS(&pipeline->state));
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
            else if constexpr (mesh)
                hr = device.CreatePipelineState(&state, IID_PPV_ARGS(&pipeline->state));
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
                state.DepthStencilState.DepthWriteMask = desc.depthReadOnly ? D3D12_DEPTH_WRITE_MASK_ZERO :
                                                                               D3D12_DEPTH_WRITE_MASK_ALL;
                state.DepthStencilState.DepthFunc = desc.depth == DepthMode::GreaterEqual
                    ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS_EQUAL;
            }
            state.SampleDesc.Count = 1;
            state.SampleMask = UINT_MAX;
            state.NumRenderTargets = desc.colorFormat == Format::NoColor ? 0u : 1u + UINT(desc.additionalColors.size());
            state.BlendState.IndependentBlendEnable = state.NumRenderTargets > 1;
            for (UINT i = 0; i < state.NumRenderTargets; ++i)
            {
                state.RTVFormats[i] = NativeFormat(i ? desc.additionalColors[i - 1].format : desc.colorFormat);
                auto& target = state.BlendState.RenderTarget[i];
                target.BlendEnable = i ? desc.additionalColors[i - 1].premultipliedAlpha : desc.premultipliedAlpha;
                target.SrcBlend = target.SrcBlendAlpha = D3D12_BLEND_ONE;
                target.DestBlend = target.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                target.BlendOp = target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                target.LogicOp = D3D12_LOGIC_OP_NOOP;
                target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            }

            if (desc.mesh.empty())
            {
                if (const auto hr = loadOrCreate(state); FAILED(hr))
                    return Failure(hr, "CreateGraphicsPipelineState " + desc.label);
            }
            else
            {
                MeshState stream;
                stream.root.value = state.pRootSignature;
                stream.task.value = {desc.task.data(), desc.task.size()};
                stream.mesh.value = {desc.mesh.data(), desc.mesh.size()};
                stream.pixel.value = state.PS;
                stream.raster.value = state.RasterizerState;
                stream.blend.value = state.BlendState;
                stream.depth.value = state.DepthStencilState;
                stream.depthFormat.value = state.DSVFormat;
                stream.targets.value.NumRenderTargets = state.NumRenderTargets;
                for (UINT i = 0; i < state.NumRenderTargets; ++i)
                    stream.targets.value.RTFormats[i] = state.RTVFormats[i];
                stream.topology.value = state.PrimitiveTopologyType;
                const D3D12_PIPELINE_STATE_STREAM_DESC native{sizeof(stream), &stream};
                if (const auto hr = loadOrCreate(native); FAILED(hr))
                    return Failure(hr, "Create mesh pipeline " + desc.label);
            }
        }
        SetLabel(pipeline->state.Get(), desc.label);
        return pipeline;
    }
}
