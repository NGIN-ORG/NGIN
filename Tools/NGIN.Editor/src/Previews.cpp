#include "Previews.hpp"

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
                        if (pixel[3] == Byte{}) continue;
                        depth[at] = z;
                        result[at][3] = pixel[3];
                        for (int j = 0; j < 3; ++j)
                            result[at][j] = Byte((std::to_integer<unsigned>(pixel[j]) *
                                                 std::to_integer<unsigned>(pixel[3]) + 127) / 255);
                    }
            }
            return result;
        }
    }

    Previews::~Previews()
    {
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
