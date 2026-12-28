#include <NGIN/Assets/Cook.hpp>
#include <NGIN/IO/FileView.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv)
try
{
    using namespace NGIN;
    if (argc != 3) throw std::runtime_error("Expected pack and source directory");
    IO::LocalFileSystem fs;
    IO::FileView expected;
    if (!expected.Open(IO::Path(argv[1]))) throw std::runtime_error("Cannot map output");
    const auto prior = expected.Data();
    const IO::Path path(argv[2]);
    const std::array sources{path.Join("tree.asset.json"), path.Join("checker.asset.json"),
                             path.Join("palette.asset.json"), path.Join("quad.asset.json")};
    const Assets::AssetId ids[]{{102}, {201}, {202}, {101}};
    for (auto cache : {prior.first(0), prior.first(8), prior})
    {
        const auto pack = Assets::Cook(fs, sources, cache);
        if (!pack) throw std::runtime_error(pack.error().CStr());
        if (!std::ranges::equal(pack->bytes, prior) || !std::ranges::equal(pack->sourceIds, ids))
            throw std::runtime_error("Cook changed pack bytes or lost input order");
        if (pack->reused != (cache.size() == prior.size() ? 4 : 0))
            throw std::runtime_error("Cook reused chunks from an invalid cache");
    }
    const auto missing = Assets::Cook(fs, std::span(sources).first(2), prior);
    if (missing || !missing.error().View().contains("Missing texture"))
        throw std::runtime_error("Prior pack supplied a missing source");
    if (Assets::Cook(fs, {}, prior)) throw std::runtime_error("Accepted empty input set");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
