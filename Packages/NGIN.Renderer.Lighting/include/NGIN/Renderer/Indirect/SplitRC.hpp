#pragma once

#include "CascadeInputs.hpp"

namespace NGIN::Renderer::Indirect
{
    // Sparse, single-frame 3D Split Radiance Cascades. The visible receivers
    // supply the ray budget, while the actual path and all merges are in 3D.
    struct SplitRC
    {
        static constexpr unsigned Fine = 65536, Mid = 16384, Far = 4096;
        static constexpr unsigned Directions = Fine * 8;
        static constexpr unsigned StatBytes = 16 * sizeof(unsigned);

        G::Device& device;
        const bool exact;
        const unsigned indexBytes, binBytes, clearBytes;
        G::Buffer table, bins, stats, readback;
        G::Pipeline clear, keys, place, trace, mergeFar, mergeMid, mergeNear, resolve;
        bool first{true};

        SplitRC(auto& arena, const CascadeLayout& layout, auto&& create, bool direct)
            : device(arena.device), exact(direct), indexBytes(2 * (exact ? Fine : Fine + Mid + Far) * sizeof(unsigned)),
              binBytes((exact ? Fine * 3 : 3 * Directions + Fine) * sizeof(Row)),
              clearBytes(indexBytes + StatBytes + (exact ? 0 : 3 * Directions * sizeof(Row)))
        {
            table = arena.Keep(arena.device.CreateBuffer({indexBytes, Memory::Device, "Split RC cell keys and links"}));
            bins = arena.Keep(arena.device.CreateBuffer({binBytes, Memory::Device, "Split RC receiver data"}));
            stats = arena.Keep(arena.device.CreateBuffer({StatBytes, Memory::Device, "Split RC counters"}));
            readback = arena.Keep(arena.device.CreateBuffer({StatBytes, Memory::Readback, "Split RC readback"}));

            const BindingLayout params{0, BindingType::ReadBuffer, layout.constants};
            constexpr BindingLayout depth{1, BindingType::SampledTexture}, surface{2, BindingType::SampledTexture};
            constexpr BindingLayout index{3, BindingType::WriteBuffer, 4}, cells{3, BindingType::ReadBuffer, 4};
            constexpr BindingLayout values{4, BindingType::WriteBuffer, sizeof(Row)}, counters{5, BindingType::WriteBuffer, 4};
            clear = exact ? create("SplitRCExactClear.cs", std::array{index, counters}, "Clear receiver indices")
                          : create("SplitRCClear.cs", std::array{index, values, counters}, "Clear Split RC intervals");
            keys = create("SplitRCKeys.cs", std::array{params, depth, surface, index}, "Index visible cells");
            place = create("SplitRCPlace.cs", std::array{params, depth, surface, index, counters}, "Link receiver cells");
            const std::array tracing{
                params, depth, surface, cells, values, counters, BindingLayout{6, BindingType::ReadBuffer, layout.triangle},
                layout.hardware ? BindingLayout{7, BindingType::AccelerationStructure}
                         : BindingLayout{7, BindingType::ReadBuffer, layout.node},
                BindingLayout{11, BindingType::ReadBuffer, layout.column}};
            if (exact)
                trace = create(layout.hardware ? "SplitRCExact.ray.cs" : "SplitRCExact.cs", tracing, "Unsplit receiver rays");
            else
            {
                trace = create(layout.hardware ? "SplitRCTrace.ray.cs" : "SplitRCTrace.cs", tracing, "Split visible rays by interval");
                mergeFar = create("SplitRCFar.cs", std::array{cells, values, counters}, "Merge far interval");
                mergeMid = create("SplitRCMid.cs", std::array{params, cells, values, counters}, "Merge middle interval");
                mergeNear = create("SplitRCNear.cs", std::array{params, depth, surface, cells, values, counters},
                                   "Merge near interval");
            }
            const std::array gather{
                params, depth, surface, cells, BindingLayout{4, BindingType::ReadBuffer, sizeof(Row)},
                BindingLayout{5, BindingType::ReadBuffer, 4}, BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
            resolve = create("SplitRCResolve.cs", gather, "Resolve Split RC receivers");
        }

        ~SplitRC()
        {
            // Read only a completed frame. Device::Read rejects any outstanding
            // pins, including an unsubmitted recorder. Never stall a view switch.
            std::array<unsigned, 16> c{};
            if (first || !device.Collect() || !device.Read(readback, 0, std::as_writable_bytes(std::span(c))))
                return;
            // Count logical payload bytes. Caching, atomic read/modify/write,
            // lookup and gather traffic need hardware counters for DRAM cost.
            const auto deposits = exact ? 0 : (c[6] + c[7] + c[8] + 3 * c[10] + 2 * c[11] + 3 * c[12]) * sizeof(unsigned);
            std::cout << "Split RC cells=" << c[0] << "/" << Fine << "," << c[1] << "/" << (exact ? 0 : Mid)
                      << "," << c[2] << "/" << (exact ? 0 : Far)
                      << " rejectedSamples=" << c[3] << "," << c[4] << "," << c[5] << " fallbackCells=" << c[9]
                      << " intervalSamples=" << c[6] << "," << c[7] << "," << c[8]
                      << " allocationBytes=" << indexBytes + binBytes + 2 * StatBytes
                      << " clearBytes=" << clearBytes << " depositBytes=" << deposits
                      << " shortRays=" << c[11] << " shortHits=" << c[12] << '\n';
        }

        void Prepare(CascadeConstants& cascade, unsigned paths, unsigned bounces, unsigned diagnostic, bool contact)
        {
            if (paths == 0 || paths > 64 || bounces != 1)
                throw std::invalid_argument("Split RC requires 1..64 rays per cell and one diffuse bounce");
            if (exact != (diagnostic == 40))
                throw std::invalid_argument("Split RC storage does not match the selected merge mode");
            cascade[7][1] = float(diagnostic);
            cascade[0][0] = float(paths);
            cascade[0][1] = float(contact && !diagnostic);
        }

        void Record(G::CommandRecorder& cmd, G::Buffer uniforms, const CascadeInputs& s,
                    bool quarterResolution, auto&& finishPass)
        {
            const auto depth = s.depth;
            const auto span = quarterResolution ? 32u : 16u;
            const auto x = (s.width + span - 1) / span, y = (s.height + span - 1) / span;
            const Binding args{uniforms}, z{depth}, normal{s.normal}, index{table}, values{bins}, counters{stats};
            constexpr auto write = Access::ComputeWrite, read = Access::ComputeRead;
            finishPass("Split RC clear");
            Check(cmd.Barrier(table, first ? Access::Undefined : read, write));
            Check(cmd.Barrier(bins, first ? Access::Undefined : read, write));
            Check(cmd.Barrier(stats, first ? Access::Undefined : Access::CopySource, write));
            if (exact)
                Check(cmd.Bind(clear, std::array{index, counters}));
            else
                Check(cmd.Bind(clear, std::array{index, values, counters}));
            Check(cmd.Dispatch((exact ? Fine : Directions) / 128));

            finishPass("Split RC index");
            Check(cmd.Barrier(table, write, write));
            Check(cmd.Bind(keys, std::array{args, z, normal, index}));
            Check(cmd.Dispatch(x, y));
            Check(cmd.Barrier(table, write, write));
            Check(cmd.Barrier(stats, write, write));
            Check(cmd.Bind(place, std::array{args, z, normal, index, counters}));
            Check(cmd.Dispatch(x, y));

            finishPass("Split RC trace");
            Check(cmd.Barrier(table, write, read));
            if (!exact)
                Check(cmd.Barrier(bins, write, write));
            Check(cmd.Barrier(stats, write, write));
            Check(cmd.Bind(trace, std::array{args, z, normal, index, values, counters, Binding{s.hits},
                                             Binding{s.trace}, Binding{s.canopy}}));
            Check(cmd.Dispatch(Fine / 64));

            auto merge = [&](const char* label, G::Pipeline pipeline, const auto& bindings, unsigned threads)
            {
                finishPass(label);
                Check(cmd.Barrier(bins, write, write));
                Check(cmd.Barrier(stats, write, write));
                Check(cmd.Bind(pipeline, bindings));
                Check(cmd.Dispatch(threads / 64));
            };
            if (!exact)
            {
                merge("Split RC far", mergeFar, std::array{index, values, counters}, Directions / 4);
                merge("Split RC middle", mergeMid, std::array{args, index, values, counters}, Directions / 4);
                merge("Split RC near", mergeNear, std::array{args, z, normal, index, values, counters}, Fine);
            }

            finishPass("Split RC resolve");
            Check(cmd.Barrier(bins, write, read));
            Check(cmd.Barrier(stats, write, read));
            Check(cmd.Bind(resolve, std::array{args, z, normal, index, values, counters, Binding{s.irradiance}}));
            Check(cmd.Dispatch((s.width + 7) / 8, (s.height + 7) / 8));
            Check(cmd.Barrier(stats, read, Access::CopySource));
            if (!first)
                Check(cmd.Barrier(readback, Access::HostRead, Access::CopyDest));
            Check(cmd.CopyBuffer(stats, 0, readback, 0, StatBytes));
            Check(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
            first = false;
        }
    };
}
