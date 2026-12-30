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
        // Fixed studio swatch for comparing parameter changes without the
        // lighting or object tint in the scene. The preview is cached by cook revision.
        constexpr UInt32 BallSize = 144;
        auto Swatch(const Assets::PackView& pack, const Assets::MeshView& mesh, std::array<F32,2> uv)
        {
            using V = Math::Vector3F;
            const auto& m = mesh.material;
            const auto& p = m.parameters;
            const auto texture = *pack.Texture(mesh.texture);
            const auto normal = pack.Texture(m.normal), orm = pack.Texture(m.orm);
            std::array<std::array<Byte,4>,BallSize * BallSize> pixels{};
            const auto light = Math::Normalize(V{-.58f,.78f,.48f});
            const auto half = Math::Normalize(light + V{0,0,1});
            for (UInt32 j = 0; j < BallSize; ++j)
                for (UInt32 i = 0; i < BallSize; ++i)
                {
                    const auto x = (2.f*i+1)/BallSize-1, y = 1-(2.f*j+1)/BallSize;
                    const auto d = 1 - x*x - y*y;
                    if (d <= 0) continue;
                    const auto z = std::sqrt(d);
                    auto n = V{x,y,z};
                    const auto sample = [&](const Assets::TextureView& tex, int channel) {
                        const auto u = (std::atan2(x,z)*.31831f+.5f)*uv[0];
                        const auto v = (.5f-std::asin(y)*.31831f)*uv[1];
                        const auto tx = std::min(UInt32(std::clamp(u,0.f,1.f)*tex.width),tex.width-1);
                        const auto ty = std::min(UInt32(std::clamp(v,0.f,1.f)*tex.height),tex.height-1);
                        return std::to_integer<UInt8>(tex.rgba8[(UIntSize(ty)*tex.width+tx)*4+channel])/255.f;
                    };
                    const auto alpha = sample(texture,3)*p.baseColor[3];
                    if (alpha < p.cutoff) continue;
                    if (normal)
                    {
                        const auto t = Math::Normalize(V{z,0,-x});
                        n = Math::Normalize(n*std::max(.001f,sample(*normal,2)*2-1) +
                            (t*(sample(*normal,0)*2-1) + Math::Cross(n,t)*(sample(*normal,1)*2-1))*p.normalScale);
                    }
                    const auto nl = Math::Dot(n,light);
                    const auto nh = std::max(0.f,Math::Dot(n,half));
                    const float rough = std::max(.08f,p.roughness*(orm ? sample(*orm,1) : 1));
                    const auto metal = p.metallic*(orm ? sample(*orm,2) : 1);
                    const auto ao = orm ? std::lerp(1.f,sample(*orm,0),p.occlusion) : 1;
                    const auto a2 = rough*rough*rough*rough;
                    const auto term = nh*nh*(a2-1)+1;
                    const auto specular = a2 / (term*term) * .28f;
                    auto& pixel = pixels[j*BallSize+i];
                    pixel[3] = Byte(std::lround(255*alpha));
                    for (int c = 0; c < 3; ++c)
                    {
                        const auto base = sample(texture,c)*p.baseColor[c];
                        const auto f0 = std::lerp(.04f,base,metal);
                        const auto direct = std::max(0.f,nl) * (base*(1-metal) + f0*specular);
                        const auto back = m.shading == Assets::MaterialTemplate::Foliage ? base*.45f*std::max(0.f,-nl) : 0;
                        const auto shaded = base*(.28f+.17f*n.Y())*ao + direct + back;
                        const auto linear = (m.shading == Assets::MaterialTemplate::Unlit ? base : shaded) + p.emission[c];
                        pixel[c] = Byte(std::lround(255*alpha*std::sqrt(std::clamp(linear,0.f,1.f))));
                    }
                }
            return pixels;
        }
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

#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
    struct Previews::Map
    {
        static constexpr int Side = 160;
        UI::TextureHandle image{};
        UInt64 generation{};
        bool terrain{};
        float extent{};
        Math::Vector2D center{};
        Containers::Vector<Scene::Stroke> strokes;
        Scene::DirectedWorld world;
        std::array<F32, Side * Side> heights{};
        std::array<Scene::Surface, Side * Side> surface{};
        std::array<std::array<UInt8, 4>, Side * Side> pixels{};

        auto Update(const Controller& app) -> bool
        {
            const auto& source = app.SurfacePreview();
            const auto& input = source.strokes;
            if (generation == app.Generation() && terrain == bool(app.groundHeight) &&
                center == app.land.center && extent == app.land.extent && std::ranges::equal(strokes, input) &&
                source.world == world)
                return false;
            generation = app.Generation();
            terrain = bool(app.groundHeight);
            center = app.land.center;
            extent = app.land.extent;
            strokes = input;
            world = source.world;

            const float pitch = extent / Side;
            const auto position = [&](int i) { return (i + .5f) * pitch - extent / 2; };
            // A single UI texture holds the relief and contour lines. Camera and
            // brush marks are drawn separately, so a moving eye needs no upload.
            Scene::Landscape row;
            row.world = world;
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
                    surface[at] = WorldTools::Sample(app,row,x,z,&heights[at]);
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
                    if (sample.road > 0)
                    {
                        const float edge = sample.road * 55;
                        pixels[at] = {channel(146+edge),channel(109+edge),channel(66+edge),255};
                    }
                    else if (sample.water > 0)
                        pixels[at] = {channel(31),channel(98+45*sample.water),channel(123+50*sample.water),255};
                    else if (sample.fern > 0)
                        pixels[at] = {channel(66),channel(91+65*sample.fern),channel(57),255};
                    else pixels[at] = sample.exclude ? std::array<UInt8, 4>{channel(109),channel(65),channel(49),255} :
                        std::array<UInt8, 4>{mix(45+warm*38,0), mix(69+27*(sample.cover-1),1), mix(60-warm*36,2), 255};
                }
            return true;
        }
    };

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
#endif

    Previews::Previews(UI::IRenderBackend& backend) : m_backend(backend) {}

    Previews::~Previews()
    {
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
        if (m_map) (void)m_backend.DestroyTexture(m_map->image);
#endif
        for (auto& item : m_items) (void)m_backend.DestroyTexture(item.image);
        for (auto& item : m_targets) (void)m_backend.DestroyTexture(item.image);
    }

    auto Previews::Upload(UInt32 width, UInt32 height, std::span<const unsigned char> rgba) -> UI::TextureHandle
    {
        if (!width || !height || width > 1024 || height > 1024 || rgba.size() != width*height*4) return {};
        auto upload = [&](Target& t) -> UI::TextureHandle {
            t.seen = m_frame;
            if (!m_backend.UpdateTexture(t.image, {{0,0,width,height},width*4,std::as_bytes(rgba)})) return {};
            return t.image;
        };
        for (auto& item : m_targets)
            if (item.width == width && item.height == height && m_frame-item.seen >= 3)
                return upload(item);
        if (m_targets.Size() >= 32) return {};
        auto image = m_backend.CreateTexture({{width,height}});
        if (!image) return {};
        m_targets.PushBack({width,height,m_frame,*image});
        return upload(m_targets[m_targets.Size()-1]);
    }

    void Previews::End()
    {
        for (auto i = m_targets.Size(); i > 0; --i)
            if (m_frame - m_targets[i-1].seen > 3)
            {
                (void)m_backend.DestroyTexture(m_targets[i-1].image);
                m_targets.Erase(i-1);
            }
        for (auto i = m_items.Size(); i > 0; --i)
            if (m_frame - m_items[i-1].seen > 3)
            {
                (void)m_backend.DestroyTexture(m_items[i-1].image);
                m_items.Erase(i-1);
            }
    }

    auto Previews::Get(const Assets::PackView& pack, UInt64 id, bool flat, bool sphere, std::array<F32,2> uv) -> UI::TextureHandle
    {
        const auto mesh = pack.Mesh({id});
        if (!mesh || !mesh->vertexCount) return {};
        const auto texture = pack.Texture(mesh->texture);
        if (!texture) return {};
        for (auto& item : m_items)
            if (item.id == id && item.mesh == mesh->revision && item.texture == texture->revision &&
                item.flat == flat && item.sphere == sphere)
            {
                item.seen = m_frame;
                return item.image;
            }
        const auto side = sphere ? BallSize : Size;
        const auto image = m_backend.CreateTexture({{side, side}});
        if (!image) return {};
        const auto upload = [&](const auto& pixels) {
            return m_backend.UpdateTexture(*image, {{0,0,side,side}, side * 4, std::as_bytes(std::span(pixels))});
        };
        if (!(sphere ? upload(Swatch(pack,*mesh,uv)) : upload(Preview(*mesh,*texture,flat))))
        {
            (void)m_backend.DestroyTexture(*image);
            return {};
        }
        m_items.PushBack({id, mesh->revision, texture->revision, m_frame, flat, sphere, *image});
        return *image;
    }
}
