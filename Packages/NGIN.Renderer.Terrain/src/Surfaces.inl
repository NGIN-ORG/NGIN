// Private player and preview resources. See tools/Cook-Surfaces.ps1 for
// channel order and source hashes. Three packs of three materials each,
// followed by the single masked branch atlas.
namespace
{
    struct Surfaces
    {
        static constexpr unsigned Count = 27;
        static constexpr unsigned OakLeaf = 24;
        std::array<Chain, Count + 1> textures;
        std::array<std::span<const G::Texture>, Count> maps;
        std::uint64_t bytes{};

        static constexpr auto LevelBytes(unsigned side) -> unsigned
        {
            const unsigned blocks = (side + 3) / 4;
            return blocks * blocks * 16;
        }

        void Load(Storage& arena, const std::filesystem::path& directory, unsigned budgetMiB)
        {
            // Evict the largest top mip first. Ties prefer keeping colour
            // and normals over scalar detail. The two tiny tails each use
            // one complete block. Never read or upload a discarded level.
            std::array<unsigned, Count + 1> sizes{};
            for (unsigned i = 0; i < sizes.size(); ++i)
            {
                sizes[i] = i == 0 || i == 15 || i == OakLeaf ? 4096 : i % 3 == 2 ? 1024 : 2048;
                for (auto side = sizes[i]; side; side >>= 1)
                    bytes += LevelBytes(side);
            }
            auto selected = sizes;
            while (bytes > budgetMiB * 1048576ull)
            {
                auto& side = *std::max_element(selected.rbegin(), selected.rend());
                if (side <= 4)
                    throw std::runtime_error("Insufficient Basin surface memory");
                bytes -= LevelBytes(side);
                side >>= 1;
            }

            auto& device = arena.device;
            unsigned i = 0;
            for (auto name : {"sward.bin", "outcrop.bin", "wood.bin", "spray.bin"})
            {
                auto fail = [&]() {
                    throw std::runtime_error(std::string("Invalid or missing Basin surfaces in ") + name);
                };
                std::ifstream file(directory / name, std::ios::binary);
                if (!file)
                    fail();
                auto cmd = Check(device.Record(G::Queue::Graphics, "Basin material upload"));
                for (unsigned j = 0; j < 9 && i < sizes.size(); ++j, ++i)
                {
                    constexpr Format formats[]{Format::BC7Srgb, Format::BC5, Format::BC7};
                    unsigned side = selected[i];
                    for (auto top = sizes[i]; top > side; top >>= 1)
                        file.seekg(LevelBytes(top), std::ios::cur);
                    auto& chain = textures[i];
                    chain = Check(device.CreateTextureSet({side, side, formats[j % 3], name}, std::bit_width(side)));
                    arena.handles.insert(arena.handles.end(), chain.begin(), chain.end());
                    if (i < maps.size())
                        maps[i] = chain;
                    for (const auto texture : chain)
                    {
                        const unsigned rows = (side + 3) / 4, stride = rows * 16;
                        const unsigned pitch = (stride + 255) & ~255u;
                        std::vector<std::byte> data(rows * pitch);
                        if (pitch == stride)
                            file.read(reinterpret_cast<char*>(data.data()), data.size());
                        else
                            for (unsigned y = 0; y < rows; ++y)
                                file.read(reinterpret_cast<char*>(data.data() + pitch * y), stride);
                        if (!file)
                            fail();
                        Storage scratch(device);
                        auto buffer = scratch.Keep(device.CreateBuffer({data.size(), Memory::Upload, name}));
                        Check(device.Write(buffer, 0, data));
                        Check(cmd.Barrier(texture, Access::Undefined, Access::CopyDest));
                        Check(cmd.CopyTexture(texture, buffer, pitch, true));
                        Check(cmd.Barrier(texture, Access::CopyDest, Access::FragmentRead));
                        side >>= 1;
                    }
                }
                if (file.peek() != std::char_traits<char>::eof())
                    fail();
                Check(device.Wait(Check(device.Submit(Check(cmd.Close())))));
                Check(device.Collect());
            }
        }
    };
} // namespace
