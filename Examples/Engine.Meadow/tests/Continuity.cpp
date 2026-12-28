// Inspect the raw, pre-encode --film 24 sequence. A sudden change in either
// direction is interesting. A spike that reverses on the next sample is
// particularly worth reviewing. These are screen measurements, not labels
// for a specific cause. A rapidly passing branch or glint also moves light.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    constexpr unsigned Width = 1280, Height = 720, Size = 80, Columns = Width / Size, Count = Columns * (Height / Size);
    using Grid = std::array<double, Count>;

    struct Measure
    {
        double largest{};
        unsigned at{}, cell{}, flags{};

        void Observe(double value, unsigned frame, unsigned block)
        {
            if (value > 25.5)
                ++flags;
            if (value > largest)
            {
                largest = value;
                at = frame;
                cell = block;
            }
        }

        void Print(const char* type) const
        {
            std::cout << type << " maximum " << largest << " at frame " << at << " block " << cell % Columns << ','
                      << cell / Columns << ", >10% of full scale " << flags << '\n';
        }
    };
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    std::ifstream file(argv[1], std::ios::binary);
    Grid prior{}, last{};
    Measure step, pulse;
    std::vector<unsigned char> data(Width * Height * 3);
    for (unsigned frame = 0; frame < 2160; ++frame)
    {
        std::string tag;
        unsigned width{}, height{}, range{};
        if (!(file >> tag >> width >> height >> range) || tag != "P6" || width != Width || height != Height ||
            range != 255 || file.get() != '\n' || !file.read(reinterpret_cast<char*>(data.data()), data.size()))
        {
            std::cerr << "Invalid frame " << frame << '\n';
            return 1;
        }
        Grid current{};
        for (unsigned block = 0; block < Count; ++block)
        {
            std::uint64_t total = 0;
            const auto corner = 3 * ((block / Columns) * Width + block % Columns) * Size;
            for (unsigned y = 0; y < Size; ++y)
            {
                const auto* row = data.data() + corner + 3 * y * Width;
                for (unsigned x = 0; x < 3 * Size; x += 3)
                    total += 2126 * row[x] + 7152 * row[x + 1] + 722 * row[x + 2];
            }
            current[block] = double(total) / (Size * Size * 10000.);
            const double delta = current[block] - last[block];
            if (frame)
                step.Observe(std::abs(delta), frame, block);
            if (frame >= 2)
            {
                const double change = last[block] - prior[block];
                if (change * delta < 0)
                    pulse.Observe(std::min(std::abs(delta), std::abs(change)), frame - 1, block);
            }
        }
        prior = last;
        last = current;
    }
    if (file.peek() != std::char_traits<char>::eof())
        return 1;
    step.Print("Step");
    pulse.Print("Reversing pulse");
    return 0;
}
