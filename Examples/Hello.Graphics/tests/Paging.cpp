#include "PageCache.hpp"
#include "Timber.hpp"

#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#ifdef NGIN_EXAMPLE_VULKAN
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#endif
#ifdef NGIN_EXAMPLE_D3D12
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <string_view>

namespace
{
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;
    using namespace NGIN::Graphics;
    using namespace Paging;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    auto Open(std::string_view api, DeviceDesc desc) -> std::unique_ptr<Device>
    {
#ifdef NGIN_EXAMPLE_D3D12
        if (api == "D3D12") return Require(D3D12::CreateDevice(desc));
#endif
#ifdef NGIN_EXAMPLE_VULKAN
        if (api == "Vulkan") return Require(Vulkan::CreateDevice(desc));
#endif
        throw std::runtime_error("Specify a compiled backend, Vulkan or D3D12");
    }

    struct Pixel
    {
        std::uint32_t colorShadow, fine;
    };

    constexpr unsigned Pixels = Screen * Screen, Bytes = Pixels * sizeof(Pixel);
    constexpr unsigned Full = 0, Coarse = 1, Paged = 2, Paths = 3;
    constexpr unsigned Frames = std::size(Route);
    using Sequence = std::array<Frame, Frames>;

    auto Simulate() -> Sequence
    {
        Sequence frames;
        Cache cache;
        unsigned uploads = 0, shadows = 0, evictions = 0, requests = 0;
        const auto start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < Frames; ++i)
        {
            const auto& frame = frames[i] = cache.Update(Route[i]);
            requests += frame.requests;
            uploads += unsigned(frame.uploads.size());
            shadows += unsigned(frame.dirty.size());
            evictions += frame.evictions;
            if (frame.requests > Slots && frame.uploads.size() != frame.evictions)
                throw std::runtime_error("Expected a full cache before flight");
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        if (frames.front().uploads.size() != 9 || !frames[1].uploads.empty() || !frames[1].dirty.empty() ||
            !frames[6].uploads.empty() || frames[6].dirty.size() != 9 || frames[12].requests <= Slots ||
            frames.back().evictions == 0 || frames.back().uploads.size() != 9)
            throw std::runtime_error("Cold, warm, wind invalidation, flight or revisit failed");
        std::cout << "views=" << Frames << " requests=" << requests << " uploads=" << uploads
                  << " shadow_updates=" << shadows << " evictions=" << evictions
                  << " cache_cpu_us=" << std::chrono::duration<double, std::micro>(elapsed).count() << '\n';
        return frames;
    }

    // One static CPU backing store for both the page uploads and the test-only
    // resident reference. The trailing 128-square mip stays pinned on the GPU.
    auto Terrain() -> std::vector<std::uint32_t>
    {
        std::vector<std::uint32_t> result(Side * Side + Page * Page);
        for (unsigned y = 0; y < Side; ++y)
        {
            const float trail = 1024 + 256 * std::sin(y * (.26f / 64));
            for (unsigned x = 0; x < Side; ++x)
            {
                const unsigned grain = ((x * 747796405u + y * 2891336453u + x * y * 277803737u) >> 27);
                const bool dirt = std::abs(float(x) - trail) < 52.f + grain * .5f;
                const auto color = dirt ? 0xFF416E93u : 0xFF234A32u;
                result[y * Side + x] = color + grain * 0x010101u;
            }
        }
        for (unsigned y = 0; y < Page; ++y)
            for (unsigned x = 0; x < Page; ++x)
            {
                unsigned r = 0, g = 0, b = 0;
                for (unsigned j = 0; j < Grid; ++j)
                    for (unsigned i = 0; i < Grid; ++i)
                    {
                        const auto c = result[(y * Grid + j) * Side + x * Grid + i];
                        r += c & 255;
                        g += (c >> 8) & 255;
                        b += (c >> 16) & 255;
                    }
                result[Side * Side + y * Page + x] = 0xFF000000u | (r >> 8) | (g & 0xFF00) | ((b >> 8) << 16);
            }
        return result;
    }

    struct Geometry
    {
        Buffer positions, indices;
        std::array<DrawIndexedArguments, Pages + 1> draws{};
    };

    struct Shadow
    {
        Texture depth;
        DrawIndexedArguments draw;
    };

    class Trial
    {
    public:
        explicit Trial(Device& device) : m_device(device) {}

        auto Run(const Sequence& frames) -> std::vector<Pixel>
        {
            Require(m_device.SetGpuTiming(true));
            Pipelines();
            const auto terrain = Terrain();
            const auto source = Stage(std::as_bytes(std::span(terrain)), "Terrain source");
            const auto tables = Allocate(sizeof(Table) * Frames, Memory::Upload, "Table source");
            m_table = Allocate(sizeof(Table), Memory::Device, "Table");
            const auto fullColor = Import(Require(m_device.CreateTexture({Side, Side, Format::RGBA8, "Resident terrain"})));
            const auto fullDepth = Import(Require(m_device.CreateTexture({Side, Side, Format::D32Float, "Resident depth"})));
            m_colors = Pool(Format::RGBA8);
            m_depths = Pool(Format::D32Float);
            for (auto& output : m_output) output = Allocate(Bytes, Memory::Device, "Ground");
            const auto readback = Allocate(Bytes * Paths * Frames, Memory::Readback, "Snapshots");

            const std::array geometry{Project(0.f), Project(1.3f)};
            Upload(source, fullColor, "Resident terrain", Side, 0);
            Upload(source, m_colors.back(), "Pinned terrain", Page, Side * Side * 4);
            for (unsigned i = 0; i < Frames; ++i)
            {
                auto& frame = frames[i];
                const auto& mesh = geometry[Route[i].wind];
                const auto offset = sizeof(Table) * i;
                Require(m_device.Write(tables, offset, std::as_bytes(std::span(frame.table))));
                m_graph.Add({"Page table", Queue::Transfer, {{tables, Access::CopySource}, {m_table, Access::CopyDest}},
                    [=, this](CommandRecorder& cmd, const RG::Resources&) {
                        return cmd.CopyBuffer(tables, offset, m_table, 0, sizeof(Table));
                    }});
                UploadPages(source, frame);
                if (!i || Route[i].wind != Route[i - 1].wind)
                {
                    Raster("Resident shadow", mesh, {{fullDepth, mesh.draws[Pages]}});
                    Raster("Pinned shadow", mesh, {{m_depths.back(), mesh.draws[Pages]}});
                }
                std::vector<Shadow> dirty;
                for (const auto slot : frame.dirty)
                    dirty.push_back({m_depths[slot], mesh.draws[frame.ids[slot]]});
                if (!dirty.empty()) Raster("Page shadows", mesh, dirty);
                Resolve("Resident resolve", fullColor, fullDepth, m_output[Full]);
                Resolve("Pinned resolve", m_colors.back(), m_depths.back(), m_output[Coarse]);
                ResolvePages(frame);
                m_graph.Add({"Readback", Queue::Transfer,
                    {{m_output[Full], Access::CopySource}, {m_output[Coarse], Access::CopySource},
                     {m_output[Paged], Access::CopySource}, {readback, Access::CopyDest, true}},
                    [this, i, readback](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                        for (unsigned j = 0; j < Paths; ++j)
                            Require(cmd.CopyBuffer(m_output[j], 0, readback, (i * Paths + j) * Bytes, Bytes));
                        return {};
                    }});
            }
            m_graph.Add({"Host", Queue::Transfer, {{readback, Access::HostRead}},
                [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true});
            Execute();
            std::vector<Pixel> result(Pixels * Paths * Frames);
            Require(m_device.Read(readback, 0, std::as_writable_bytes(std::span(result))));
            for (auto handle : m_owned) Require(m_device.Destroy(handle));
            return result;
        }

    private:
        Device& m_device;
        RG::Graph m_graph;
        std::vector<ResourceHandle> m_owned;
        std::vector<Texture> m_colors, m_depths;
        Buffer m_table{};
        std::array<Buffer, Paths> m_output{};
        Pipeline m_shadow{}, m_resident{}, m_paged{};

        template<class T>
        auto Import(T resource, Access initial = Access::Undefined) -> T
        {
            Require(m_graph.Import(resource, initial));
            m_owned.push_back(resource);
            return resource;
        }

        auto Pool(Format format) -> std::vector<Texture>
        {
            auto views = Require(m_device.CreateTextureSet({Page, Page, format, "Page cache"}, 1, Slots + 1));
            for (auto texture : views) Import(texture);
            return views;
        }

        auto Allocate(std::size_t bytes, Memory memory, const std::string& label) -> Buffer
        {
            const auto initial = memory == Memory::Upload ? Access::CopySource :
                                 memory == Memory::Readback ? Access::CopyDest : Access::Undefined;
            return Import(Require(m_device.CreateBuffer({bytes, memory, label})), initial);
        }

        auto Stage(std::span<const std::byte> bytes, const std::string& label) -> Buffer
        {
            const auto source = Allocate(bytes.size(), Memory::Upload, label);
            Require(m_device.Write(source, 0, bytes));
            return source;
        }

        auto StaticBuffer(std::span<const std::byte> bytes) -> Buffer
        {
            const auto source = Stage(bytes, "Geometry source");
            const auto target = Allocate(bytes.size(), Memory::Device, "Geometry");
            m_graph.Add({"Geometry", Queue::Transfer, {{source, Access::CopySource}, {target, Access::CopyDest}},
                [source, target, size = bytes.size()](CommandRecorder& cmd, const RG::Resources&) {
                    return cmd.CopyBuffer(source, 0, target, 0, size);
                }});
            return target;
        }

        void Pipelines()
        {
            using enum BindingType;
            const auto format = SC::FormatFor(m_device.Info().api);
            const auto make = [&](const PipelineDesc& desc) {
                Require(SC::ValidatePipeline(desc, m_device.Info().api));
                auto handle = Require(m_device.CreatePipeline(desc));
                m_owned.push_back(handle);
                return handle;
            };
            const std::array shadow{BindingLayout{0, ReadBuffer, 16}};
            const std::array fixed{BindingLayout{0, SampledTexture}, BindingLayout{1, SampledTexture},
                                   BindingLayout{2, ReadBuffer, 4}, BindingLayout{3, WriteBuffer, 8}};
            const std::array paged{BindingLayout{0, SampledTexture, 0, 2 * Slots},
                                   BindingLayout{32, SampledTexture}, BindingLayout{33, SampledTexture},
                                   BindingLayout{34, ReadBuffer, 4}, BindingLayout{35, WriteBuffer, 8}};
            m_shadow = make({.vertex = SC::FindShader("ShadowPage.vs", format), .bindings = shadow,
                             .colorFormat = Format::NoColor, .label = "Sun", .depth = DepthMode::GreaterEqual});
            m_resident = make({.compute = SC::FindShader("ResolveResident.cs", format),
                               .bindings = fixed, .label = "Resident"});
            m_paged = make({.compute = SC::FindShader("ResolvePages.cs", format),
                            .bindings = paged, .label = "Pages"});
        }

        auto Project(float wind) -> Geometry
        {
            // Snap the light-space XY vertices to a common 1/16-pixel grid.
            // Bin conservatively, duplicating triangles that cross tile edges.
            const auto trees = Timber::Forest(wind);
            if (trees.size() >= (1u << 17)) throw std::runtime_error("Vertex index exceeds packed range");
            std::vector<std::array<float, 4>> positions;
            for (auto p : trees)
                positions.push_back({std::round((p.x - .375f * p.y) * 256) / 16,
                                     std::round((p.z - .25f * p.y) * 256) / 16, p.y / 16, 1});
            std::array<std::vector<unsigned>, Pages + 1> bins;
            for (unsigned i = 0; i < positions.size(); i += 3)
            {
                const auto a = positions[i], b = positions[i + 1], c = positions[i + 2];
                const auto tile = [](float p) { return std::clamp(int(p / Page), 0, int(Grid) - 1); };
                const auto x0 = tile(std::min({a[0], b[0], c[0]})), x1 = tile(std::max({a[0], b[0], c[0]}));
                const auto y0 = tile(std::min({a[1], b[1], c[1]})), y1 = tile(std::max({a[1], b[1], c[1]}));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x)
                        bins[y * Grid + x].insert(bins[y * Grid + x].end(), {i, i + 1, i + 2});
                bins[Pages].insert(bins[Pages].end(), {i, i + 1, i + 2});
            }
            Geometry mesh;
            std::vector<std::uint32_t> indices;
            for (unsigned id = 0; id <= Pages; ++id)
            {
                mesh.draws[id] = {unsigned(bins[id].size()), 1, unsigned(indices.size()), 0, 0};
                for (unsigned vertex : bins[id]) indices.push_back((id << 17) | vertex);
            }
            std::cout << "wind=" << wind << " triangles=" << positions.size() / 3
                      << " page_bin_bytes=" << (indices.size() - positions.size()) * 4 << '\n';
            mesh.positions = StaticBuffer(std::as_bytes(std::span(positions)));
            mesh.indices = StaticBuffer(std::as_bytes(std::span(indices)));
            return mesh;
        }

        void Upload(Buffer source, Texture target, const char* name, unsigned side, unsigned offset)
        {
            m_graph.Add({name, Queue::Transfer, {{source, Access::CopySource}, {target, Access::CopyDest}},
                [=](CommandRecorder& cmd, const RG::Resources&) {
                    return cmd.CopyTexture(target, source, side * 4, true, {}, offset);
                }});
        }

        void UploadPages(Buffer source, const Frame& frame)
        {
            if (frame.uploads.empty()) return;
            std::vector<RG::ResourceUse> uses{{source, Access::CopySource}};
            std::vector<std::pair<Texture, unsigned>> copies;
            for (auto slot : frame.uploads)
            {
                const auto id = frame.ids[slot];
                uses.push_back({m_colors[slot], Access::CopyDest});
                copies.emplace_back(m_colors[slot], ((id / Grid) * Side + id % Grid) * Page * 4);
            }
            m_graph.Add({"Page terrain", Queue::Transfer, std::move(uses),
                [=](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                    for (auto [target, offset] : copies)
                        Require(cmd.CopyTexture(target, source, Side * 4, true, {}, offset));
                    return {};
                }});
        }

        void Raster(const char* label, const Geometry& mesh, const std::vector<Shadow>& targets)
        {
            std::vector<RG::ResourceUse> uses{{mesh.positions, Access::VertexRead}, {mesh.indices, Access::IndexRead}};
            for (const auto& target : targets) uses.push_back({target.depth, Access::DepthWrite});
            m_graph.Add({label, Queue::Graphics, std::move(uses),
                [this, positions = mesh.positions, indices = mesh.indices, targets]
                (CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                    for (const auto& target : targets)
                    {
                        Require(cmd.BeginRendering({}, {.clearDepth = 0.f}, target.depth));
                        Require(cmd.Bind(m_shadow, std::array{Binding{positions}}));
                        Require(cmd.SetIndexBuffer(indices));
                        if (target.draw.indexCount) Require(cmd.DrawIndexed(target.draw));
                        Require(cmd.EndRendering());
                    }
                    return {};
                }});
        }

        void Resolve(const char* label, Texture color, Texture depth, Buffer output)
        {
            m_graph.Add({label, Queue::Compute,
                {{color, Access::ComputeRead}, {depth, Access::ComputeRead},
                 {m_table, Access::ComputeRead}, {output, Access::ComputeWrite}},
                [=, this](CommandRecorder& cmd, const RG::Resources&) {
                    Require(cmd.Bind(m_resident, std::array{Binding{color}, Binding{depth}, Binding{m_table}, Binding{output}}));
                    return cmd.Dispatch(Screen / 8, Screen / 8);
                }});
        }

        void ResolvePages(const Frame& frame)
        {
            std::vector<RG::ResourceUse> uses{{m_colors.back(), Access::ComputeRead},
                {m_depths.back(), Access::ComputeRead}, {m_table, Access::ComputeRead},
                {m_output[Paged], Access::ComputeWrite}};
            std::array<Texture, 2 * Slots> tiles;
            tiles.fill(m_colors.back());
            for (unsigned i = 0; i < Slots; ++i)
            {
                if (frame.ids[i] == Missing) continue;
                tiles[i] = m_colors[i];
                tiles[Slots + i] = m_depths[i];
                uses.push_back({tiles[i], Access::ComputeRead});
                uses.push_back({tiles[Slots + i], Access::ComputeRead});
            }
            m_graph.Add({"Page resolve", Queue::Compute, std::move(uses),
                [this, tiles](CommandRecorder& cmd, const RG::Resources&) {
                    Require(cmd.Bind(m_paged, std::array{Binding{.textures = tiles},
                        Binding{m_colors.back()}, Binding{m_depths.back()}, Binding{m_table}, Binding{m_output[Paged]}}));
                    return cmd.Dispatch(Screen / 8, Screen / 8);
                }});
        }

        void Execute()
        {
            const auto plan = Require(m_graph.Compile());
            const auto points = Require(plan.Execute(m_device));
            Require(m_device.Wait(points.back()));
            const auto samples = Require(m_device.DrainGpuTimings());
            const auto timings = Require(plan.PassTimings(points, samples));
            std::map<std::string, std::vector<double>> costs;
            for (std::size_t i = 0; i < timings.size(); ++i)
            {
                if (!timings[i] || !std::isfinite(*timings[i]) || *timings[i] < 0)
                    throw std::runtime_error("Invalid GPU timing");
                costs[plan.Passes()[i].name].push_back(*timings[i] / 1000.);
            }
            for (const auto& [name, values] : costs)
            {
                double sum = 0;
                for (auto cost : values) sum += cost;
                std::cout << name << " count=" << values.size() << " gpu_us=" << sum << " first=" << values.front() << '\n';
            }
        }
    };

    void Capture(const std::string& path, const Pixel* data)
    {
        std::ofstream color(path + ".ppm", std::ios::binary);
        std::ofstream mask(path + ".pgm", std::ios::binary);
        color << "P6\n" << Screen << ' ' << Screen << "\n255\n";
        mask << "P5\n" << Screen << ' ' << Screen << "\n255\n";
        for (unsigned i = 0; i < Pixels; ++i)
        {
            const unsigned p = data[i].colorShadow, shadow = p >> 24;
            for (unsigned shift : {0, 8, 16}) color.put(char(((p >> shift) & 255) * (510 - shadow) / 510));
            mask.put(char(shadow));
        }
        if (!color.flush() || !mask.flush()) throw std::runtime_error("Capture failed");
    }

    void Compare(const Sequence& frames, const std::vector<Pixel>& data, const std::string& prefix)
    {
        unsigned fine = 0, seams = 0, fallback = 0, differingColor = 0, differingShadow = 0, occluded = 0;
        unsigned windChange = 0;
        for (unsigned i = 0; i < Frames; ++i)
        {
            const auto& frame = frames[i];
            const auto* full = data.data() + i * Paths * Pixels;
            const auto* coarse = full + Coarse * Pixels;
            const auto* paged = full + Paged * Pixels;
            const auto& table = frame.table;
            unsigned wrong = 0, wrongColor = 0;
            for (unsigned j = 0; j < Pixels; ++j)
            {
                const auto x = table[Pages] + (j % Screen) * table[Pages + 2];
                const auto y = table[Pages + 1] + (j / Screen) * table[Pages + 2];
                bool resident = true;
                for (auto v : {y, y + 1})
                    for (auto u : {x, x + 1})
                    {
                        const auto id = (v / Page) * Grid + u / Page, slot = table[id];
                        if (slot == Missing) resident = false;
                        else if (slot >= Slots || frame.ids[slot] != id) throw std::runtime_error("Stale page table");
                    }
                const auto expected = resident ? full[j] : coarse[j];
                if (paged[j].fine != resident || expected.fine != resident || paged[j].colorShadow != expected.colorShadow)
                {
                    if (wrong++ < 10)
                        std::cerr << "Mismatch at frame " << i << " texel " << x << "," << y << " expected "
                                  << expected.colorShadow << " actual " << paged[j].colorShadow << '\n';
                    wrongColor += ((expected.colorShadow ^ paged[j].colorShadow) & 0xFFFFFF) != 0;
                }
                if (!resident && frame.requests <= Slots) throw std::runtime_error("Unnecessary fallback");
                fine += resident;
                seams += resident && (x % Page == Page - 1 || y % Page == Page - 1);
                fallback += !resident;
                const auto delta = paged[j].colorShadow ^ full[j].colorShadow;
                differingColor += (delta & 0xFFFFFF) != 0;
                differingShadow += (delta >> 24) != 0;
                occluded += (full[j].colorShadow >> 24) != 0;
                if (i == 6) windChange += (paged[j].colorShadow >> 24) != ((paged - Paths * Pixels)[j].colorShadow >> 24);
                if (i == Frames - 1 && paged[j].colorShadow != data[Paged * Pixels + j].colorShadow)
                    throw std::runtime_error("Revisit differs from the original pose");
            }
            if (wrong)
                throw std::runtime_error("Pixel mismatches " + std::to_string(wrong) +
                                         " including material " + std::to_string(wrongColor));
            if (!prefix.empty() && (i == 0 || i == 6 || frame.requests > Slots))
            {
                auto path = prefix + "-" + std::to_string(Route[i].tick);
                Capture(path + "-resident", full);
                Capture(path + "-pinned", coarse);
                Capture(path + "-paged", paged);
            }
        }
        std::cout << "fine_pixels=" << fine << " fine_seams=" << seams << " fallback_pixels=" << fallback
                  << " fallback_color_delta=" << differingColor << " fallback_shadow_delta=" << differingShadow
                  << " wind_changes=" << windChange << " occluded=" << occluded << '\n';
        if (!seams || !fallback || !differingColor || !differingShadow || !windChange || !occluded || occluded == Pixels * Frames)
            throw std::runtime_error("Missing coverage, wind, pressure or seam evidence");
    }
}

int main(int argc, char** argv)
try
{
    DeviceDesc desc;
    bool capture = false;
    for (int i = 2; i < argc; ++i)
    {
        const std::string_view flag(argv[i]);
        if (flag == "--validation") desc.validation = true;
        else if (flag == "--allow-software") desc.allowSoftware = true;
        else if (flag == "--capture") capture = true;
        else throw std::runtime_error("Unknown flag");
    }
    const auto frames = Simulate();
    const std::string api = argc > 1 ? argv[1] : "";
    auto device = Open(api, desc);
    const auto& info = device->Info();
    const auto budget = device->Budget();
    const auto available = budget.budget - std::min(budget.budget, budget.usage);
    std::cout << api << ' ' << info.adapter << " sampled=" << info.maxSampledTextures << " layers=" << info.maxTextureLayers
              << " timing=" << info.gpuTimestamps << " available=" << (budget.available ? std::to_string(available) : "unknown")
              << " cache_bytes=" << ((Slots + 1) * Page * Page * 8 + sizeof(Table))
              << " resident_bytes=" << Side * Side * 8 << '\n';
    if (info.maxSampledTextures < 2 * Slots + 2 || info.maxTextureLayers <= Slots || !info.gpuTimestamps ||
        info.maxTextureWidth < Side || info.maxTextureHeight < Side || (budget.available && available < (128u << 20)))
    {
        std::cout << "Paging trial unsupported or insufficient space for simultaneous references and readback\n";
        return 77;
    }
    const auto data = Trial(*device).Run(frames);
    Compare(frames, data, capture ? api : "");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
