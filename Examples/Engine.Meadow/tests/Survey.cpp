// Map the actual population and route independently of GPU page selection.
// One pixel is a 4 m candidate cell. Top is -Z. This is a data illustration.
#include "../src/Basin.hpp"
#include "../src/Canopy.hpp"
#include <NGIN/Renderer/Terrain/Tile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>

namespace
{
    constexpr int Width = 768, Height = 1280;
    using Color = std::array<unsigned char, 3>;
    Color pixels[Height][Width];
    unsigned stems[Height][Width];
    float heights[Height][Width];

    auto Mix(Color a, Color b, float t) -> Color
    {
        for (int i = 0; i < 3; i++)
            a[i] = static_cast<unsigned char>(std::lerp(float(a[i]), float(b[i]), std::clamp(t, 0.f, 1.f)));
        return a;
    }

    void Flight(int radius, Color ink)
    {
        for (int tick = 0; tick <= 5400; ++tick)
        {
            const auto eye = Meadow::BasinCamera("flight", tick / 5400.f, true);
            const int x = int((eye.x + 1536) / 4), y = int((eye.z + 2560) / 4);
            for (int j = -radius; j <= radius; ++j)
                for (int i = -radius; i <= radius; ++i)
                    if (i * i + j * j <= radius * radius && x + i >= 0 && x + i < Width && y + j >= 0 && y + j < Height)
                        pixels[y + j][x + i] = ink;
        }
    }
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    unsigned population = 0, sector = 0, empty = 0;
    unsigned regions[5][3]{};
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
        {
            const float u = 4.f * x - 1536, v = 4.f * y - 2560;
            const auto count = Meadow::CountStems({u, v, 4, 0}, false);
            population += count;
            regions[y / 256][x / 256] += count;
            if (u >= -512 && u < 512 && v >= -512 && v < 512)
                sector += count;
            stems[y][x] = count;
            heights[y][x] = Meadow::BasinHeight(u + 2, v + 2);
        }

    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
        {
            const int east = std::min(x + 1, Width - 1), west = std::max(0, x - 1);
            const int north = std::max(0, y - 1), south = std::min(Height - 1, y + 1);
            const float h = heights[y][x];
            const float dx = heights[y][east] - heights[y][west], dz = heights[south][x] - heights[north][x];
            const float shade = std::clamp(.69f + .61f * (dx + dz) / std::sqrt(64 + dx * dx + dz * dz), .35f, 1.18f);
            unsigned occupied = 0;
            for (int j = north; j <= south; ++j)
                for (int i = west; i <= east; ++i)
                    occupied += stems[j][i];
            auto land = Mix({193, 188, 128}, {207, 212, 206}, (h - 100) / 115);
            land = Mix(land, {19, 71, 55}, occupied * .088f + stems[y][x] * .29f);
            for (auto& channel : land)
                channel = static_cast<unsigned char>(shade * channel);
            if (h <= 0)
                land = {66, 166, 200};
            if ((x == 256 || x == 511) && y >= 512 && y < 768 && (y % 12) < 7)
                land = {255, 255, 255};
            if ((y == 512 || y == 767) && x >= 256 && x < 512 && (x % 12) < 7)
                land = {255, 255, 255};
            pixels[y][x] = land;
            if (x % 8 == 0 && y % 8 == 0)
            {
                unsigned trees = 0;
                for (int j = 0; j < 8; ++j)
                    for (int i = 0; i < 8; ++i)
                        trees += stems[y + j][x + i];
                empty += trees == 0;
            }
        }
    Flight(3, {36, 38, 33});
    Flight(1, {255, 182, 64});
    std::ofstream out(argv[1], std::ios::binary);
    out << "P6\n" << Width << " " << Height << "\n255\n";
    out.write(reinterpret_cast<const char*>(pixels), sizeof(pixels));
    out.close();
    for (auto& row : regions)
        std::cout << row[0] << " " << row[1] << " " << row[2] << "\n";
    std::cout << "Reach " << population << ", sector " << sector << ", treeless 32 m cells " << empty << "/15360\n";
    return !out || population != 474244 || sector != 36545;
}
