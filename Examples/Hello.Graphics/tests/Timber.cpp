#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "Timber.hpp"
#include "TimberShader.hpp"

#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace Timber
{
    using Microsoft::WRL::ComPtr;
    using Buffer = ComPtr<ID3D12Resource>;
    constexpr UINT Rounds = 18, Markers = 4;
    constexpr UINT MaskBytes = Pixels * sizeof(UINT);
    constexpr UINT TimestampBytes = Rounds * Markers * sizeof(UINT64);

    void Check(HRESULT hr, const char* operation)
    {
        if (FAILED(hr)) throw std::runtime_error(std::string(operation) + " failed (" + std::to_string(hr) + ")");
    }

    auto SelectAdapter() -> ComPtr<ID3D12Device5>
    {
        ComPtr<IDXGIFactory6> factory;
        Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
        for (UINT i = 0;; ++i)
        {
            ComPtr<IDXGIAdapter1> adapter;
            auto hr = factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
            if (hr == DXGI_ERROR_NOT_FOUND) return {};
            Check(hr, "EnumAdapterByGpuPreference");
            DXGI_ADAPTER_DESC1 desc{};
            Check(adapter->GetDesc1(&desc), "GetDesc1");
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            ComPtr<ID3D12Device5> device;
            if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device)))) continue;
            D3D12_FEATURE_DATA_D3D12_OPTIONS5 ray{};
            D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
            if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &ray, sizeof(ray))) ||
                ray.RaytracingTier < D3D12_RAYTRACING_TIER_1_1 ||
                FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) ||
                model.HighestShaderModel < D3D_SHADER_MODEL_6_5) continue;
            std::wcout << desc.Description << L" DXR 1.1\n";
            return device;
        }
    }

    auto Allocate(ID3D12Device5& device, UINT64 bytes, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state) -> Buffer
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = type;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = bytes;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (type == D3D12_HEAP_TYPE_DEFAULT) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        Buffer result;
        Check(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                             IID_PPV_ARGS(&result)), "CreateCommittedResource");
        return result;
    }

    auto Upload(ID3D12Device5& device, const void* data, std::size_t bytes) -> Buffer
    {
        auto buffer = Allocate(device, bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        void* mapped{};
        const D3D12_RANGE empty{};
        Check(buffer->Map(0, &empty, &mapped), "Map upload");
        std::memcpy(mapped, data, bytes);
        buffer->Unmap(0, nullptr);
        return buffer;
    }

    void Transition(ID3D12GraphicsCommandList4& list, ID3D12Resource* buffer,
                    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {buffer, 0, before, after};
        list.ResourceBarrier(1, &barrier);
    }

    void Publish(ID3D12GraphicsCommandList4& list)
    {
        // Order AS reads, writes and reuse of the shared scratch allocation.
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        list.ResourceBarrier(1, &barrier);
    }

    struct Acceleration
    {
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes{};
        Buffer result;

        void Prepare(ID3D12Device5& device)
        {
            build.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                                 D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            build.Inputs.NumDescs = 1;
            build.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            device.GetRaytracingAccelerationStructurePrebuildInfo(&build.Inputs, &sizes);
            if (!sizes.ResultDataMaxSizeInBytes) throw std::runtime_error("Invalid acceleration structure size");
            result = Allocate(device, sizes.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                              D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
            build.DestAccelerationStructureData = result->GetGPUVirtualAddress();
        }

        void Record(ID3D12GraphicsCommandList4& list, const Buffer& scratch, bool refit) const
        {
            auto current = build;
            current.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
            if (refit)
            {
                current.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
                current.SourceAccelerationStructureData = current.DestAccelerationStructureData;
            }
            list.BuildRaytracingAccelerationStructure(&current, 0, nullptr);
            Publish(list);
        }
    };

    auto RootSignature(ID3D12Device5& device) -> ComPtr<ID3D12RootSignature>
    {
        D3D12_ROOT_PARAMETER parameters[2]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[0].Descriptor.ShaderRegister = 0;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        parameters[1].Descriptor.ShaderRegister = 1;
        const D3D12_ROOT_SIGNATURE_DESC layout{2, parameters};
        ComPtr<ID3DBlob> blob;
        Check(D3D12SerializeRootSignature(&layout, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr), "SerializeRootSignature");
        ComPtr<ID3D12RootSignature> root;
        Check(device.CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)),
              "CreateRootSignature");
        return root;
    }

    void Verify(const std::array<Mesh, 2>& meshes, std::span<const UINT> masks, bool capture)
    {
        UINT changed{};
        for (unsigned state = 0; state < meshes.size(); ++state)
        {
            const auto reference = Reference(meshes[state]);
            const auto actual = masks.subspan(state * Pixels, Pixels);
            UINT blocked{}, differences{}, ambiguous{};
            for (UINT i = 0; i < Pixels; ++i)
            {
                if (actual[i] > 1) throw std::runtime_error("Invalid shadow mask");
                blocked += actual[i];
                if (actual[i] != reference.shadow[i])
                {
                    if (reference.edge[i]) ++ambiguous;
                    else ++differences;
                }
                if (state && actual[i] != masks[i]) ++changed;
            }
            std::cout << (state ? "Gust" : "Still") << " shadowed " << blocked << "/" << Pixels
                      << ", disagreements " << differences << ", edge differences " << ambiguous << '\n';
            if (!blocked || blocked == Pixels || differences) throw std::runtime_error("Ray shadow mask mismatch");
            if (capture)
            {
                std::ofstream file(state ? "timber-gust.pgm" : "timber-still.pgm", std::ios::binary);
                file << "P5\n" << Side << " " << Side << "\n255\n";
                for (auto hit : actual) file.put(static_cast<char>(hit ? 0 : 255));
                if (!file) throw std::runtime_error("Failed to capture ray mask");
            }
        }
        if (!changed) throw std::runtime_error("Refit did not move shadows");
        std::cout << "Wind changed " << changed << " ground samples\n";
    }

    void Timings(std::span<const UINT64> times, UINT64 frequency)
    {
        const auto us = 1.e6 / static_cast<double>(frequency);
        for (unsigned strategy = 0; strategy < 2; ++strategy)
        {
            std::cout << (strategy ? "Refit" : "Rebuild");
            for (UINT stage = 0; stage < 4; ++stage)
            {
                std::array<double, 8> values{};
                for (UINT i = 0; i < values.size(); ++i)
                {
                    const auto base = (strategy * 9 + i + 1) * Markers;
                    const auto begin = stage == 3 ? 0 : stage;
                    const auto end = stage == 3 ? 3 : stage + 1;
                    values[i] = (times[base + end] - times[base + begin]) * us;
                }
                std::ranges::sort(values);
                constexpr const char* labels[] = {" BLAS ", ", TLAS ", ", trace ", ", total "};
                std::cout << labels[stage] << (values[3] + values[4]) / 2 << " us";
            }
            std::cout << '\n';
        }
    }

    void Run(ID3D12Device5& device, bool capture)
    {
        ComPtr<ID3D12CommandQueue> queue;
        const D3D12_COMMAND_QUEUE_DESC queueDesc{D3D12_COMMAND_LIST_TYPE_DIRECT};
        Check(device.CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
        UINT64 frequency{};
        Check(queue->GetTimestampFrequency(&frequency), "GetTimestampFrequency");
        ComPtr<ID3D12CommandAllocator> allocator;
        Check(device.CreateCommandAllocator(queueDesc.Type, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator");
        ComPtr<ID3D12GraphicsCommandList4> list;
        Check(device.CreateCommandList(0, queueDesc.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list)), "CreateCommandList");
        const auto root = RootSignature(device);
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = root.Get();
        pipeline.CS = {s_timber, sizeof(s_timber)};
        ComPtr<ID3D12PipelineState> state;
        Check(device.CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&state)), "CreateComputePipelineState");

        const std::array meshes{Forest(0), Forest(1.3f)};
        const auto bytes = meshes.front().size() * sizeof(Point);
        if (meshes[1].size() != meshes[0].size()) throw std::runtime_error("Wind changed topology");
        std::array<Buffer, 2> vertices, uploads, masks;
        for (std::size_t i = 0; i < meshes.size(); ++i)
        {
            uploads[i] = Upload(device, meshes[i].data(), bytes);
            vertices[i] = Allocate(device, bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
            Transition(*list.Get(), vertices[i].Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyBufferRegion(vertices[i].Get(), 0, uploads[i].Get(), 0, bytes);
            Transition(*list.Get(), vertices[i].Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            masks[i] = Allocate(device, MaskBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
            Transition(*list.Get(), masks[i].Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
        geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        geometry.Triangles.VertexCount = static_cast<UINT>(meshes[0].size());
        geometry.Triangles.VertexBuffer = {vertices[0]->GetGPUVirtualAddress(), sizeof(Point)};
        Acceleration bottom, top;
        bottom.build.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        bottom.build.Inputs.pGeometryDescs = &geometry;
        bottom.Prepare(device);
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        instance.Transform[0][0] = instance.Transform[1][1] = instance.Transform[2][2] = 1.f;
        instance.InstanceMask = 0xff;
        instance.AccelerationStructure = bottom.build.DestAccelerationStructureData;
        auto instances = Upload(device, &instance, sizeof(instance));
        top.build.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        top.build.Inputs.InstanceDescs = instances->GetGPUVirtualAddress();
        top.Prepare(device);
        const auto scratchBytes = std::max({bottom.sizes.ScratchDataSizeInBytes, bottom.sizes.UpdateScratchDataSizeInBytes,
                                             top.sizes.ScratchDataSizeInBytes, top.sizes.UpdateScratchDataSizeInBytes});
        auto scratch = Allocate(device, scratchBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
        Transition(*list.Get(), scratch.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        std::cout << meshes[0].size() / 3 << " triangles, BLAS / TLAS / scratch bytes "
                  << bottom.sizes.ResultDataMaxSizeInBytes << " / " << top.sizes.ResultDataMaxSizeInBytes
                  << " / " << scratchBytes << '\n';
        const auto output = Allocate(device, MaskBytes * 4 + TimestampBytes, D3D12_HEAP_TYPE_READBACK,
                                     D3D12_RESOURCE_STATE_COPY_DEST);
        const D3D12_QUERY_HEAP_DESC queryDesc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, Rounds * Markers};
        ComPtr<ID3D12QueryHeap> queries;
        Check(device.CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&queries)), "CreateQueryHeap");
        list->SetPipelineState(state.Get());
        list->SetComputeRootSignature(root.Get());
        list->SetComputeRootShaderResourceView(0, top.build.DestAccelerationStructureData);
        UINT marker{};
        const auto stamp = [&] { list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, marker++); };
        for (UINT round = 0; round < Rounds; ++round)
        {
            const bool update = round >= Rounds / 2;
            geometry.Triangles.VertexBuffer.StartAddress = vertices[round % 2]->GetGPUVirtualAddress();
            list->SetComputeRootUnorderedAccessView(1, masks[round % 2]->GetGPUVirtualAddress());
            stamp();
            bottom.Record(*list.Get(), scratch, update);
            stamp();
            top.Record(*list.Get(), scratch, update);
            stamp();
            list->Dispatch(Side / 8, Side / 8, 1);
            Publish(*list.Get());
            stamp();
            if (round + 1 == Rounds / 2 || round + 1 == Rounds)
            {
                for (UINT i = 0; i < masks.size(); ++i)
                {
                    Transition(*list.Get(), masks[i].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    list->CopyBufferRegion(output.Get(), ((update ? 2 : 0) + i) * MaskBytes, masks[i].Get(), 0, MaskBytes);
                    Transition(*list.Get(), masks[i].Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                }
            }
        }
        list->ResolveQueryData(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, marker, output.Get(), 4 * MaskBytes);
        Check(list->Close(), "Close");
        ComPtr<ID3D12Fence> fence;
        Check(device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
        ID3D12CommandList* lists[]{list.Get()};
        queue->ExecuteCommandLists(1, lists);
        Check(queue->Signal(fence.Get(), 1), "Signal");
        Check(fence->SetEventOnCompletion(1, nullptr), "Wait for DXR");
        Check(device.GetDeviceRemovedReason(), "Device removed");
        std::vector<UINT> images(4 * Pixels);
        std::array<UINT64, Rounds * Markers> times{};
        void* mapped{};
        Check(output->Map(0, nullptr, &mapped), "Map readback");
        std::memcpy(images.data(), mapped, 4 * MaskBytes);
        std::memcpy(times.data(), static_cast<std::byte*>(mapped) + 4 * MaskBytes, TimestampBytes);
        const D3D12_RANGE empty{};
        output->Unmap(0, &empty);
        if (!std::equal(images.begin(), images.begin() + 2 * Pixels, images.begin() + 2 * Pixels))
            throw std::runtime_error("Refit visibility differed from rebuild");
        Verify(meshes, images, capture);
        Timings(times, frequency);
    }

    void Diagnostics(const ComPtr<ID3D12Device5>& device)
    {
        ComPtr<ID3D12InfoQueue> info;
        Check(device.As(&info), "Acquire validation queue");
        for (UINT64 i = 0; i < info->GetNumStoredMessages(); ++i)
        {
            SIZE_T size{};
            Check(info->GetMessage(i, nullptr, &size), "Get diagnostic size");
            std::vector<std::byte> bytes(size);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
            Check(info->GetMessage(i, message, &size), "Get diagnostic");
            if (message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR)
                throw std::runtime_error(message->pDescription);
            if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING) std::cerr << message->pDescription << '\n';
        }
    }
}

int main(int argc, char** argv)
{
    using namespace Timber;
    try
    {
        bool validation{}, capture{};
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view flag(argv[i]);
            if (flag == "--validation") validation = true;
            else if (flag == "--capture") capture = true;
            else if (!flag.empty()) throw std::runtime_error("Unknown flag");
        }
        if (validation)
        {
            ComPtr<ID3D12Debug1> debug;
            Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)), "D3D12 debug layer");
            debug->EnableDebugLayer();
            wchar_t value[2]{};
            if (GetEnvironmentVariableW(L"NGIN_D3D12_GPU_VALIDATION", value, 2) == 1 && value[0] == L'1')
                debug->SetEnableGPUBasedValidation(TRUE);
        }
        const auto device = SelectAdapter();
        if (!device)
        {
            std::cout << "Hardware DXR 1.1 and Shader Model 6.5 required\n";
            return 77;
        }
        Run(*device.Get(), capture);
        if (validation) Diagnostics(device);
    }
    catch (const std::exception& e)
    {
        std::cerr << "Timber: " << e.what() << '\n';
        return 1;
    }
}
