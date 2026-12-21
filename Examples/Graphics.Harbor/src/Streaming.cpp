#include "Streaming.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <fstream>
#include <future>
#include <mutex>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace Harbor
{
    namespace
    {
        namespace G = NGIN::Graphics;
        namespace fs = std::filesystem;
        constexpr std::array<unsigned, 4> Sides{64, 128, 256, 512};
        constexpr std::array Names{"plaster", "roof", "stone", "wood", "leaf", "rock", "fabric", "metal"};
        static_assert(Names.size() == MapCount);
        constexpr float Tau = 2.f * std::numbers::pi_v<float>;

        struct Pixel
        {
            std::uint8_t light, normalX, normalY, roughness;
        };
        static_assert(sizeof(Pixel) == 4);
        using Pixels = std::vector<Pixel>;
        using Levels = std::array<std::size_t, MapCount>;

        constexpr auto Bytes(std::size_t level) -> std::uint64_t
        {
            return Sides[level] * Sides[level] * sizeof(Pixel);
        }

        auto Pack(float value) -> std::uint8_t
        {
            return static_cast<std::uint8_t>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
        }

        auto Fract(float x) -> float { return x - std::floor(x); }

        auto Smooth(float a, float b, float x) -> float
        {
            const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
            return t * t * (3.f - 2.f * t);
        }

        auto Edge(float x) -> float { return 0.5f - std::abs(Fract(x) - 0.5f); }

        // Wrap lattice coordinates before hashing, including negative neighbours.
        // Every octave and the finite differences at both texture edges are periodic.
        auto Cell(int x, int y, int width, int height, std::uint32_t seed) -> float
        {
            const auto ix = static_cast<std::uint32_t>((x % width + width) % width);
            const auto iy = static_cast<std::uint32_t>((y % height + height) % height);
            auto bits = ix * 0x9e3779b9u ^ iy * 0x85ebca6bu ^ seed * 0xc2b2ae35u;
            bits = (bits ^ (bits >> 16)) * 0x7feb352du;
            bits = (bits ^ (bits >> 15)) * 0x846ca68bu;
            return static_cast<float>((bits ^ (bits >> 16)) >> 8) * (2.f / 16777215.f) - 1.f;
        }

        auto Noise(float u, float v, int width, int height, std::uint32_t seed) -> float
        {
            const float x = u * static_cast<float>(width);
            const float y = v * static_cast<float>(height);
            const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(y));
            const float tx = Smooth(0, 1, Fract(x)), ty = Smooth(0, 1, Fract(y));
            const auto row = [&](int k)
            {
                return std::lerp(Cell(i, k, width, height, seed), Cell(i + 1, k, width, height, seed), tx);
            };
            return std::lerp(row(j), row(j + 1), ty);
        }

        struct Sample
        {
            float light, height, roughness;
        };

        // Vertex color supplies the hue. Surface relief is measured in metres
        // over one 3 m repeat so the normal strength survives resolution changes.
        auto Material(Surface surface, float u, float v, float grain) -> Sample
        {
            const auto seed = 41u * static_cast<unsigned>(surface);
            const float cloud = Noise(u, v, 4, 4, seed + 1);
            const float wear = Noise(u, v, 19, 19, seed + 2);
            const float grit = Noise(u, v, 97, 97, seed + 3);
            switch (surface)
            {
                case Surface::Plaster:
                {
                    const float pitting = Smooth(0.55f, 0.9f, grit + 0.22f * wear);
                    return {0.705f + 0.067f * cloud + 0.032f * wear + 0.037f * grain - 0.12f * pitting,
                            0.004f * wear + 0.0015f * grit + 0.0007f * grain - 0.002f * pitting,
                            0.82f + 0.065f * wear + 0.08f * pitting};
                }
                case Surface::Roof:
                {
                    const float x = 14.f * u + 0.025f * wear;
                    const float y = 9.f * v + 0.045f * cloud + 0.022f * wear;
                    const float roll = 0.5f - 0.5f * std::cos(Tau * x);
                    const float lap = Smooth(0.f, 0.095f, Edge(y));
                    const float clay = Cell(int(std::floor(x)), int(std::floor(y)), 14, 9, 17);
                    return {0.49f + 0.17f * lap + 0.11f * roll + 0.085f * clay + 0.036f * grit + 0.026f * wear,
                            0.026f * roll + 0.012f * Fract(y) * lap + 0.0015f * grit,
                            0.69f + 0.065f * clay + 0.055f * wear};
                }
                case Surface::Stone:
                {
                    const float y = 8.f * v + 0.048f * wear + 0.032f * grit;
                    const auto row = int(std::floor(y));
                    const float x = 5.f * u + 0.5f * float(row & 1) + 0.035f * wear + 0.021f * grit;
                    const float stone = Cell(int(std::floor(x)), row, 5, 8, 193);
                    const float joint = Smooth(0.001f, 0.0105f, std::min(Edge(x) / 5.f, Edge(y) / 8.f));
                    return {0.45f + joint * (0.28f + 0.092f * stone) + 0.059f * wear + 0.045f * grit + 0.026f * grain,
                            (0.014f + 0.003f * stone) * joint + 0.003f * wear + 0.0015f * grit,
                            0.89f - 0.08f * joint + 0.073f * grit};
                }
                case Surface::Wood:
                {
                    const float y = 9.f * v;
                    const int board = int(std::floor(y));
                    const float x = 2.f * u + Cell(0, board, 1, 9, 3);
                    const float plank = Cell(int(std::floor(x)), board, 2, 9, 23);
                    const float bevel = Smooth(0.001f, 0.005f, std::min(Edge(y) / 9.f, Edge(x) / 2.f));
                    const float knotX = (Fract(x) - 0.55f - 0.2f * plank) * 9.f;
                    const float knotY = (Fract(y) - 0.45f - 0.18f * plank) * 2.4f;
                    const float knot = std::exp(-5.f * (knotX * knotX + knotY * knotY));
                    const float fiber = Noise(u, v + 0.004f * cloud + 0.013f * knot, 5, 150, 77);
                    const float rings = std::sin(Tau * (55.f * v + 0.42f * cloud + 0.12f * wear + 1.4f * knot));
                    const float nailX = (Edge(x) - 0.03f) * 4.5f;
                    const float nailY = Edge(y) - 0.23f;
                    const float nail = 1.f - Smooth(0.018f, 0.043f, std::sqrt(nailX * nailX + nailY * nailY));
                    return {0.38f + (0.325f + 0.08f * plank) * bevel + 0.072f * fiber + 0.036f * rings -
                                0.23f * knot - 0.28f * nail + 0.028f * grit,
                            0.0065f * bevel + 0.0014f * fiber + 0.0006f * rings - 0.002f * nail,
                            0.69f + 0.09f * fiber - 0.28f * nail};
                }
                case Surface::Leaf:
                {
                    const float veins = std::abs(std::sin(Tau * (9.f * v + 0.6f * cloud + 0.21f * wear)));
                    const float rib = 1.f - Smooth(0.f, 0.21f, veins);
                    const float spots = Smooth(0.1f, 0.7f, wear + 0.4f * grit);
                    return {0.66f + 0.098f * cloud + 0.14f * wear + 0.08f * grit + 0.106f * spots + 0.054f * rib,
                            0.013f * wear + 0.003f * grit + 0.002f * rib,
                            0.6f + 0.11f * cloud - 0.085f * spots};
                }
                case Surface::Rock:
                {
                    const float fold = 13.f * v + 2.f * u + cloud + 0.26f * wear + 0.065f * grit;
                    const float layer = std::cos(Tau * fold);
                    const float crevice = 1.f - Smooth(0.004f, 0.085f, Edge(fold));
                    return {0.7f + 0.09f * cloud + 0.091f * wear + 0.047f * grit + 0.051f * layer - 0.135f * crevice,
                            0.024f * cloud + 0.01f * wear + 0.002f * grit + 0.005f * layer - 0.006f * crevice,
                            0.88f + 0.072f * wear};
                }
                case Surface::Fabric:
                {
                    const float x = 96.f * u + 0.38f * cloud, y = 96.f * v + 0.32f * wear;
                    const float warp = std::cos(Tau * x), weft = std::cos(Tau * y);
                    const float crossing = std::sin(0.5f * Tau * x) * std::sin(0.5f * Tau * y);
                    const float weave = std::lerp(warp, weft, 0.5f + 0.5f * crossing);
                    return {0.7f + 0.048f * cloud + 0.04f * weave + 0.024f * grain,
                            0.009f * cloud + 0.001f * weave + 0.0004f * grain, 0.86f + 0.046f * weave};
                }
                case Surface::Metal:
                {
                    const float brush = Noise(u, v, 5, 210, 609);
                    const float oxide = Smooth(0.29f, 0.85f, cloud + 0.34f * wear + 0.12f * grit);
                    const float seam = 1.f - Smooth(0.001f, 0.012f, Edge(4.f * u));
                    return {0.728f + 0.058f * brush + 0.025f * grain - 0.135f * oxide - 0.105f * seam,
                            0.00045f * brush + 0.0011f * oxide * grit - 0.0028f * seam,
                            0.235f + 0.094f * brush + 0.38f * oxide + 0.034f * grain};
                }
                default: throw std::runtime_error("No material map for this harbor surface");
            }
        }

        auto Generate(Surface surface) -> Pixels
        {
            constexpr auto side = Sides.back();
            constexpr float gradient = float(side) / 6.f;
            std::vector<Sample> samples(side * side);
            Pixels pixels(side * side);
            for (unsigned y = 0; y < side; ++y)
                for (unsigned x = 0; x < side; ++x)
                    samples[y * side + x] = Material(surface, (float(x) + 0.5f) / side, (float(y) + 0.5f) / side,
                                                     Cell(int(x), int(y), side, side, 5));
            const auto height = [&](unsigned x, unsigned y) { return samples[(y % side) * side + x % side].height; };
            for (unsigned y = 0; y < side; ++y)
                for (unsigned x = 0; x < side; ++x)
                {
                    const auto& sample = samples[y * side + x];
                    const float dx = (height(x + side - 1, y) - height(x + 1, y)) * gradient;
                    const float dy = (height(x, y + side - 1) - height(x, y + 1)) * gradient;
                    const float scale = 0.5f / std::sqrt(1.f + dx * dx + dy * dy);
                    pixels[y * side + x] = {Pack(sample.light), Pack(0.5f + dx * scale),
                                            Pack(0.5f + dy * scale), Pack(sample.roughness)};
                }
            return pixels;
        }

        auto Downsample(const Pixels& source, unsigned side) -> Pixels
        {
            Pixels result(side * side);
            for (unsigned y = 0; y < side; ++y)
                for (unsigned x = 0; x < side; ++x)
                {
                    float light{}, nx{}, ny{}, nz{}, roughness{};
                    for (unsigned j = 0; j < 2; ++j)
                        for (unsigned i = 0; i < 2; ++i)
                        {
                            const Pixel p = source[(y * 2 + j) * (side * 2) + x * 2 + i];
                            const float dx = p.normalX / 127.5f - 1.f, dy = p.normalY / 127.5f - 1.f;
                            nx += dx;
                            ny += dy;
                            nz += std::sqrt(std::max(0.f, 1.f - dx * dx - dy * dy));
                            light += p.light / 255.f;
                            roughness += float(p.roughness) * p.roughness / (255.f * 255.f);
                        }
                    const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
                    // Preserve unresolved microfacet variance as additional roughness.
                    const float variance = std::max(0.f, 1.f - length * 0.25f);
                    result[y * side + x] = {Pack(light * 0.25f), Pack(0.5f + 0.5f * nx / length),
                                            Pack(0.5f + 0.5f * ny / length),
                                            Pack(std::sqrt(roughness * 0.25f + variance))};
                }
            return result;
        }

        // The layout is fixed and tiny. Never use a file-supplied size for an
        // allocation or a file-supplied offset for a seek.
        struct Header
        {
            std::uint32_t magic, recipe, material, side;
            std::array<std::uint32_t, Sides.size()> checksums;
        };
        static_assert(sizeof(Header) == 32);
        constexpr std::uint32_t Magic = 0x50414d48; // HMAP
        constexpr std::uint32_t Recipe = 1;

        constexpr auto Offset(std::size_t level) -> std::streamoff
        {
            std::streamoff result = sizeof(Header);
            for (std::size_t i = 0; i < level; ++i) result += static_cast<std::streamoff>(Bytes(i));
            return result;
        }

        auto Checksum(const Pixels& pixels) -> std::uint32_t
        {
            // Adler-32 catches damaged or partially written pages.
            std::uint32_t a = 1, b = 0;
            for (const auto value : std::as_bytes(std::span(pixels)))
            {
                a = (a + static_cast<std::uint8_t>(value)) % 65521;
                b = (b + a) % 65521;
            }
            return b << 16 | a;
        }

        auto Read(const fs::path& path, std::size_t material, std::size_t level, Pixels& pixels) -> bool
        {
            std::ifstream input(path, std::ios::binary | std::ios::ate);
            if (!input || input.tellg() != Offset(Sides.size())) return false;
            Header header{};
            input.seekg(0);
            input.read(reinterpret_cast<char*>(&header), sizeof(header));
            if (!input || header.magic != Magic || header.recipe != Recipe ||
                header.material != material || header.side != Sides.back()) return false;
            pixels.resize(Sides[level] * Sides[level]);
            input.seekg(Offset(level));
            input.read(reinterpret_cast<char*>(pixels.data()), static_cast<std::streamsize>(Bytes(level)));
            return input && Checksum(pixels) == header.checksums[level];
        }

        void Write(const fs::path& path, std::size_t material)
        {
            Header header{Magic, Recipe, static_cast<std::uint32_t>(material), Sides.back(), {}};
            std::array<Pixels, Sides.size()> chain;
            chain.back() = Generate(static_cast<Surface>(material));
            for (std::size_t i = chain.size() - 1; i > 0; --i) chain[i - 1] = Downsample(chain[i], Sides[i - 1]);
            for (std::size_t i = 0; i < chain.size(); ++i) header.checksums[i] = Checksum(chain[i]);

            auto temporary = path;
            temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
            try
            {
                std::ofstream output;
                output.exceptions(std::ios::failbit | std::ios::badbit);
                output.open(temporary, std::ios::binary);
                output.write(reinterpret_cast<const char*>(&header), sizeof(header));
                for (std::size_t i = 0; i < chain.size(); ++i)
                    output.write(reinterpret_cast<const char*>(chain[i].data()), static_cast<std::streamsize>(Bytes(i)));
                output.close();
                fs::rename(temporary, path);
            }
            catch (const std::exception& error)
            {
                std::error_code ignored;
                fs::remove(temporary, ignored);
                throw std::runtime_error("Writing harbor map " + path.string() + " failed: " + error.what());
            }
        }

        struct Page
        {
            std::size_t material, level;
            Pixels pixels;
            bool generated{};
        };

        // This runs exclusively on the worker. Validate only the requested
        // level during play, so startup does not prefetch every large page.
        auto Load(const fs::path& cache, std::size_t material, std::size_t level) -> Page
        {
            const auto path = cache / (std::string(Names[material]) + ".hmap");
            Page page{material, level, {}};
            if (!Read(path, material, level, page.pixels))
            {
                Write(path, material);
                page.generated = true;
                if (!Read(path, material, level, page.pixels))
                    throw std::runtime_error("Invalid cooked harbor map " + path.string());
            }
            return page;
        }

        // A single worker and a single mailbox. In normal play there is only
        // one future, so camera motion cannot accumulate a backlog of reads.
        class Worker
        {
        public:
            template<typename Function>
            auto Schedule(Function function)
            {
                std::packaged_task<std::invoke_result_t<Function>()> task(std::move(function));
                auto result = task.get_future();
                {
                    std::lock_guard lock(m_mutex);
                    if (m_job.valid()) throw std::logic_error("Harbor streaming mailbox full");
                    m_job = std::packaged_task<void()>(std::move(task));
                }
                m_ready.notify_one();
                return result;
            }

        private:
            std::mutex m_mutex;
            std::condition_variable_any m_ready;
            std::packaged_task<void()> m_job;
            std::jthread m_thread{[this](std::stop_token stop)
            {
                while (!stop.stop_requested())
                {
                    std::unique_lock lock(m_mutex);
                    if (!m_ready.wait(lock, stop, [this] { return m_job.valid(); })) break;
                    auto work = std::move(m_job);
                    lock.unlock();
                    work();
                }
            }};
        };

        struct Coverage
        {
            Vec3 a, b;
            float weight;
        };

        // Centers of representative patches in BuildScene. Bias broad, highly
        // visible features over small fittings at the same camera distance.
        constexpr std::array<Coverage, MapCount> CoverageCenters{{
            {{2, 5, 0}, {-11, 12, -1}, 1.12f}, // village and lighthouse
            {{2, 8, 0}, {8, 7, 1}, 1.14f},     // roof slopes
            {{-6, 2, 3}, {5, 1, 5}, 1.04f},    // bridge and quay
            {{10, 1, 7}, {1, 1, 6}, 1.02f},    // jetties
            {{-8, 6, -3}, {9, 5, -2}, 0.94f},
            {{-12, 3, 1}, {13, 2, 0}, 1.03f},
            {{-3, 3, 9}, {6, 2, 8}, 0.98f},    // sails
            {{-11, 12, -1}, {-11, 8, -1}, 0.86f}
        }};

        auto Distance(Vec3 a, Vec3 b) -> float
        {
            const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        struct Plan
        {
            Levels target{};
            std::array<float, MapCount> importance{};
        };

        auto PlanLevels(Vec3 eye, const Levels& resident, std::uint64_t budget) -> Plan
        {
            Plan plan;
            for (std::size_t i = 0; i < MapCount; ++i)
            {
                const auto& patch = CoverageCenters[i];
                const float range = std::min(Distance(eye, patch.a), Distance(eye, patch.b));
                plan.importance[i] = patch.weight / std::max(1.f, range);
            }
            std::uint64_t used = MapCount * Bytes(0);
            // Allocate successive levels in projected-coverage order. A small
            // retention bias prevents swapping maps around a distance boundary.
            constexpr std::array ranges{38.f, 27.f, 18.f};
            for (;;)
            {
                float best = 1.f;
                std::size_t choice = MapCount;
                for (std::size_t i = 0; i < MapCount; ++i)
                {
                    const auto level = plan.target[i];
                    if (level == Sides.size() - 1 || used + Bytes(level + 1) - Bytes(level) > budget) continue;
                    const float score = plan.importance[i] * ranges[level] * (resident[i] > level ? 1.06f : 1.f);
                    if (score > best)
                    {
                        best = score;
                        choice = i;
                    }
                }
                if (choice == MapCount) break;
                const auto old = plan.target[choice]++;
                used += Bytes(old + 1) - Bytes(old);
            }
            return plan;
        }

        template<typename T>
        auto Require(G::Result<T> result) -> T
        {
            if (!result) throw std::runtime_error("Harbor texture upload: " + result.error().message);
            return std::move(result).value();
        }

        struct Temporary
        {
            G::Device& device;
            G::ResourceHandle handle;

            ~Temporary()
            {
                if (handle.device) static_cast<void>(device.Destroy(handle));
            }
        };
    }

    void Streaming::Cook(const fs::path& cacheDirectory)
    {
        Worker worker;
        worker.Schedule([&]
        {
            fs::create_directories(cacheDirectory);
            for (std::size_t i = 0; i < MapCount; ++i)
                for (std::size_t level = 0; level < Sides.size(); ++level)
                    static_cast<void>(Load(cacheDirectory, i, level));
        }).get();
    }

    struct Streaming::Impl
    {
        G::Device& device;
        fs::path cache;
        StreamingStats stats;
        std::array<G::Texture, MapCount> textures{};
        Levels resident{};
        std::array<G::QueuePoint, 2> uploads{};
        std::size_t nextUpload{};
        std::future<Page> pending;
        Worker worker;

        Impl(G::Device& graphics, fs::path directory, std::uint64_t budget)
            : device(graphics), cache(std::move(directory))
        {
            if (budget < MapCount * Bytes(0))
                throw std::runtime_error("Harbor texture budget cannot hold all eight 64x64 fallback maps");
            stats.budgetBytes = budget;
        }

        ~Impl()
        {
            for (const auto texture : textures)
                if (texture.device) static_cast<void>(device.Destroy(texture));
        }

        void Initialize()
        {
            // Build missing packs once at startup, before any frame can sample
            // an uninitialized binding. This is the only synchronous disk phase.
            auto fallback = worker.Schedule([this]
            {
                fs::create_directories(cache);
                std::array<Page, MapCount> pages{};
                for (std::size_t i = 0; i < MapCount; ++i) pages[i] = Load(cache, i, 0);
                return pages;
            }).get();
            for (const auto& page : fallback)
            {
                stats.cacheHits += !page.generated;
                stats.generated += page.generated;
                stats.readBytes += Bytes(page.level);
                UploadAvailable(true);
                Publish(page);
            }
        }

        auto UploadAvailable(bool wait) -> bool
        {
            // The RHI retains each staging buffer until its queue point retires.
            // Two slots cap live staging payload at 2 MiB, even on a stalled GPU.
            auto& point = uploads[nextUpload];
            if (point.value && !Require(device.Poll(point)))
            {
                if (!wait) return false;
                Require(device.Wait(point));
            }
            point = {};
            return true;
        }

        void Publish(const Page& page)
        {
            const auto i = page.material;
            const auto side = Sides[page.level];
            const std::string name = std::string("Harbor ") + Names[i] + " " + std::to_string(side);
            auto staging = Require(device.CreateBuffer({Bytes(page.level), G::Memory::Upload, name + " staging"}));
            Temporary releaseBuffer{device, staging};
            Require(device.Write(staging, 0, std::as_bytes(std::span(page.pixels))));
            auto texture = Require(device.CreateTexture({side, side, G::Format::RGBA8, name}));
            Temporary releaseTexture{device, texture};
            auto commands = Require(device.Record(G::Queue::Graphics, name + " upload"));
            Require(commands.Barrier(texture, G::Access::Undefined, G::Access::CopyDest));
            Require(commands.CopyTexture(texture, staging, side * 4, true));
            Require(commands.Barrier(texture, G::Access::CopyDest, G::Access::FragmentRead));
            uploads[nextUpload] = Require(device.Submit(Require(commands.Close())));
            nextUpload = (nextUpload + 1) % uploads.size();

            // Render-graph imports run later on this same physical queue. Only
            // publish after a successful submit. Old frames retain the old image.
            const auto old = std::exchange(textures[i], texture);
            releaseTexture.handle = {};
            if (old.device)
            {
                stats.residentBytes -= Bytes(resident[i]);
                ++stats.replaced;
                stats.evicted += resident[i] > page.level;
                Require(device.Destroy(old));
            }
            resident[i] = page.level;
            stats.residentBytes += Bytes(page.level);
            stats.uploadedBytes += Bytes(page.level);
        }

        void Request(const Plan& plan)
        {
            // Shrink the least visible excess levels before consuming the
            // released budget. Then serve the most visible missing level first.
            std::size_t choice = MapCount;
            std::pair<bool, float> best{};
            for (std::size_t i = 0; i < MapCount; ++i)
            {
                if (resident[i] == plan.target[i]) continue;
                const bool shrink = resident[i] > plan.target[i];
                const std::pair score{shrink, shrink ? -plan.importance[i] : plan.importance[i]};
                if (choice == MapCount || score > best)
                {
                    best = score;
                    choice = i;
                }
            }
            if (choice != MapCount)
                pending = worker.Schedule([directory = cache, choice, level = plan.target[choice]]
                {
                    return Load(directory, choice, level);
                });
        }

        void Update(Vec3 eye, bool deterministic)
        {
            const auto plan = PlanLevels(eye, resident, stats.budgetBytes);
            stats.pending = 0;
            for (std::size_t i = 0; i < MapCount; ++i) stats.pending += plan.target[i] != resident[i];

            if (!pending.valid()) Request(plan);
            if (!pending.valid()) return;
            if (!deterministic && pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            if (!UploadAvailable(deterministic)) return;

            auto page = pending.get();
            stats.readBytes += Bytes(page.level);
            stats.generated += page.generated;
            const auto i = page.material;
            const auto cost = stats.residentBytes - Bytes(resident[i]) + Bytes(page.level);
            if (plan.target[i] == page.level && cost <= stats.budgetBytes)
            {
                Publish(page);
                --stats.pending;
            }
            // Stale pages are discarded when the camera or budget decision has
            // changed. No future is chained off the discarded request.
            if (!deterministic && stats.pending) Request(plan);
        }
    };

    Streaming::Streaming(G::Device& device, fs::path cacheDirectory, std::uint64_t budgetBytes)
        : m_impl(std::make_unique<Impl>(device, std::move(cacheDirectory), budgetBytes))
    {
        m_impl->Initialize();
    }

    Streaming::~Streaming() = default;

    void Streaming::Update(Vec3 eye, bool deterministic) { m_impl->Update(eye, deterministic); }

    auto Streaming::Textures() const noexcept -> const std::array<G::Texture, MapCount>&
    {
        return m_impl->textures;
    }

    auto Streaming::Stats() const noexcept -> StreamingStats { return m_impl->stats; }
}
