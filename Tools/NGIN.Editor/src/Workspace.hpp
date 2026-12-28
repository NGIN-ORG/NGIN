#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Text/String.hpp>
#include <filesystem>
#include <string_view>

namespace NGIN::Editor
{
    enum class Pipeline { TwoD, ThreeD };

    struct Product
    {
        Text::String id, name;
        std::filesystem::path manifest;
        Pipeline pipeline;
    };

    using Products = Containers::Vector<Product>;

    struct SceneFiles
    {
        std::filesystem::path scene, pack;
        Text::String configuration;
        std::filesystem::path boundary;
        Containers::Vector<std::filesystem::path> assetInputs; // Relative to boundary.
    };

    // Unsupported or inconsistent snapshots throw std::runtime_error.
    [[nodiscard]] auto ReadWorkspace(std::string_view json) -> Products;
    // The returned reference borrows the workspace's product list.
    [[nodiscard]] auto ResolveProduct(const Products& products, std::string_view snapshotJson) -> const Product&;
    [[nodiscard]] auto ResolveScene(const Product& product, std::string_view snapshotJson,
                                    const std::filesystem::path& output = {}) -> SceneFiles;
}
