#include "Previews.hpp"
#include "Controller.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace NGIN::Editor
{
    namespace
    {
        constexpr UInt32 Size = 56;
        using Image = std::array<std::array<Byte, 4>, Size * Size>;

        struct Point
        {
            double x, y, z, u, v;
        };

        // Small orthographic previews only. No viewport readback or per-frame
        // geometry copies. Both packed streams may be unaligned.
        auto Preview(Assets::MeshView mesh, Assets::TextureView texture, bool flat) -> Image
        {
            const auto& material = flat ? Assets::MaterialParameters{} : mesh.material.parameters;
            const auto project = [&](UInt32 index) {
                F32 a[5];
                std::memcpy(a, mesh.vertices.data() + UIntSize(index) * sizeof(a), sizeof(a));
                const double x = a[0], y = a[1], z = a[2];
                if (flat) return Point{x, -y, z, a[3], a[4]};
                const double back = .5 * x + .866 * z;
                return Point{.866 * x - .5 * z, -.94 * y + .342 * back, .342 * y + .94 * back, a[3], a[4]};
            };
            auto min = project(0), max = min;
            for (UInt32 i = 1; i < mesh.vertexCount; ++i)
            {
                const auto p = project(i);
                min.x = std::min(p.x, min.x); min.y = std::min(p.y, min.y);
                max.x = std::max(p.x, max.x); max.y = std::max(p.y, max.y);
            }
            const double scale = (Size - 3) / std::max({max.x - min.x, max.y - min.y, 1.e-30});
            const auto vertex = [&](UInt32 n) {
                UInt32 i;
                std::memcpy(&i, mesh.indices.data() + UIntSize(n) * sizeof(i), sizeof(i));
                auto p = project(i);
                p.x = Size * .5 + (p.x - (max.x + min.x) * .5) * scale;
                p.y = Size * .5 + (p.y - (max.y + min.y) * .5) * scale;
                return p;
            };
            const auto cross = [](Point a, Point b, double x, double y) {
                return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
            };
            Image result{};
            std::array<double, Size * Size> depth;
            depth.fill(-std::numeric_limits<double>::infinity());
            for (UInt32 i = 0; i < mesh.indexCount; i += 3)
            {
                const auto a = vertex(i), b = vertex(i+1), c = vertex(i+2);
                const auto area = cross(a, b, c.x, c.y);
                if (std::abs(area) < 1.e-8) continue;
                const int right = int(std::max({a.x, b.x, c.x})), bottom = int(std::max({a.y, b.y, c.y}));
                for (int y = int(std::min({a.y, b.y, c.y})); y <= bottom; ++y)
                    for (int x = int(std::min({a.x, b.x, c.x})); x <= right; ++x)
                    {
                        const auto u = cross(b,c,x+.5,y+.5) / area, v = cross(c,a,x+.5,y+.5) / area;
                        const auto w = 1 - u - v;
                        if (u < 0 || v < 0 || w < 0) continue;
                        const auto at = y * Size + x;
                        const auto z = a.z * u + b.z * v + c.z * w;
                        if (z <= depth[at]) continue;
                        const auto texel = [](double t, UInt32 extent) {
                            return std::min(UInt32(std::clamp(t, 0., 1.) * extent), extent - 1);
                        };
                        const auto s = texel(a.u * u + b.u * v + c.u * w, texture.width);
                        const auto t = texel(a.v * u + b.v * v + c.v * w, texture.height);
                        const auto pixel = texture.rgba8.data() + (UIntSize(t) * texture.width + s) * 4;
                        const auto alpha = material.baseColor[3] * std::to_integer<unsigned>(pixel[3]);
                        if (alpha < .5f || alpha < 255 * material.cutoff) continue;
                        depth[at] = z;
                        result[at][3] = Byte(std::lround(alpha));
                        for (int j = 0; j < 3; ++j)
                        {
                            const auto base = material.baseColor[j] * std::to_integer<unsigned>(pixel[j]) / 255;
                            result[at][j] = Byte(std::lround(alpha * std::min(1.f, base + material.emission[j])));
                        }
                    }
            }
            return result;
        }
    }

    struct Previews::Map
    {
        static constexpr int Side = 160;
        UI::TextureHandle image{};
        UInt64 generation{};
        bool terrain{};
        float extent{};
        Math::Vector2D center{};
        Containers::Vector<Scene::Stroke> strokes;
        std::array<F32, Side * Side> heights{};
        std::array<Scene::Surface, Side * Side> surface{};
        std::array<std::array<UInt8, 4>, Side * Side> pixels{};

        auto Update(const Controller& app) -> bool
        {
            const auto& input = app.SurfacePreview().strokes;
            if (generation == app.Generation() && terrain == bool(app.groundHeight) &&
                center == app.land.center && extent == app.land.extent && std::ranges::equal(strokes, input))
                return false;
            generation = app.Generation();
            terrain = bool(app.groundHeight);
            center = app.land.center;
            extent = app.land.extent;
            strokes = input;

            const float pitch = extent / Side;
            const auto position = [&](int i) { return (i + .5f) * pitch - extent / 2; };
            // A single UI texture holds the relief and contour lines. Camera and
            // brush marks are drawn separately, so a moving eye needs no upload.
            Scene::Landscape row;
            for (int j = 0; j < Side; ++j)
            {
                const auto z = F32(center.Y()) + position(j);
                row.strokes.Clear();
                for (const auto& stroke : strokes)
                    if (std::abs(z - stroke.z) < stroke.radius) row.strokes.PushBack(stroke);
                for (int i = 0; i < Side; ++i)
                {
                    const auto x = F32(center.X()) + position(i);
                    const auto at = j * Side + i;
                    surface[at] = row.Sample(x, z);
                    heights[at] = surface[at].raise + (terrain ? app.groundHeight(x, z, {}) : 0.f);
                }
            }
            const auto contour = std::clamp(extent / 128, .25f, 4.f);
            for (int j = 0; j < Side; ++j)
                for (int i = 0; i < Side; ++i)
                {
                    const int at = j * Side + i;
                    const auto h = heights[at], left = heights[at - (i != 0)], top = heights[at - (j ? Side : 0)];
                    const float dx = (h - left) / pitch, dz = (h - top) / pitch;
                    const float light = std::clamp((.55f + .62f * dx + .56f * dz) /
                                                   std::sqrt(1 + dx * dx + dz * dz), 0.f, 1.f);
                    const auto band = std::floor(h / contour);
                    const bool line = std::floor(left / contour) != band || std::floor(top / contour) != band;
                    const float relief = (light - .5f) * 52 + (line ? 13 : 0);
                    const auto& sample = surface[at];
                    const float warm = std::clamp(sample.raise, -1.f, 1.f);
                    const auto channel = [&](float c) { return UInt8(std::clamp(c + relief, 0.f, 255.f)); };
                    constexpr float zones[][3]{{}, {116,121,63}, {24,82,84}, {102,145,95}, {157,89,44}};
                    const auto& zone = zones[UIntSize(sample.biome)];
                    const auto mix = [&](float c, int i) { return channel(std::lerp(c, zone[i], sample.biomeWeight)); };
                    pixels[at] = sample.exclude ? std::array<UInt8, 4>{channel(109),channel(65),channel(49),255} :
                        std::array<UInt8, 4>{mix(45+warm*38,0), mix(69+27*(sample.cover-1),1), mix(60-warm*36,2), 255};
                }
            return true;
        }
    };

    Previews::Previews(UI::IRenderBackend& backend) : m_backend(backend) {}

    auto Previews::Relief(const Controller& app) -> UI::TextureHandle
    {
        constexpr auto side = Map::Side;
        if (!m_map)
        {
            const auto texture = m_backend.CreateTexture({{side, side}});
            if (!texture) return {};
            m_map = std::make_unique<Map>();
            m_map->image = *texture;
        }
        if (m_map->Update(app) && !m_backend.UpdateTexture(m_map->image,
                {{0, 0, side, side}, side * 4, std::as_bytes(std::span(m_map->pixels))}))
        {
            (void)m_backend.DestroyTexture(m_map->image);
            m_map.reset();
            return {};
        }
        return m_map->image;
    }

    Previews::~Previews()
    {
        if (m_map) (void)m_backend.DestroyTexture(m_map->image);
        for (auto& item : m_items) (void)m_backend.DestroyTexture(item.image);
    }

    void Previews::End()
    {
        for (auto i = m_items.Size(); i > 0; --i)
            if (m_frame - m_items[i-1].seen > 3)
            {
                (void)m_backend.DestroyTexture(m_items[i-1].image);
                m_items.Erase(i-1);
            }
    }

    auto Previews::Get(const Assets::PackView& pack, UInt64 id, bool flat) -> UI::TextureHandle
    {
        const auto mesh = pack.Mesh({id});
        if (!mesh || !mesh->vertexCount) return {};
        const auto texture = pack.Texture(mesh->texture);
        if (!texture) return {};
        for (auto& item : m_items)
            if (item.id == id && item.mesh == mesh->revision && item.texture == texture->revision && item.flat == flat)
            {
                item.seen = m_frame;
                return item.image;
            }
        const auto image = m_backend.CreateTexture({{Size, Size}});
        if (!image) return {};
        const auto pixels = Preview(*mesh, *texture, flat);
        if (!m_backend.UpdateTexture(*image, {{0,0,Size,Size}, Size * 4, std::as_bytes(std::span(pixels))}))
        {
            (void)m_backend.DestroyTexture(*image);
            return {};
        }
        m_items.PushBack({id, mesh->revision, texture->revision, m_frame, flat, *image});
        return *image;
    }
}
