#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/IO/IFileSystem.hpp>
#include <NGIN/IO/Path.hpp>
#include <NGIN/Text/String.hpp>
#include <vector>

namespace NGIN::Assets
{
    struct CookedPack
    {
        Containers::Vector<Byte> bytes;
        Containers::Vector<AssetId> sourceIds; // One ID per input, in caller order.
        UIntSize reused{};
    };

    // Host-only. Read the given asset documents and return a validated pack
    // without publishing it. The optional prior pack is borrowed for this call.
    [[nodiscard]] auto Cook(IO::IFileSystem& files, std::span<const IO::Path> inputs,
                            std::span<const Byte> prior = {}) -> Utilities::Expected<CookedPack, Text::String>;

    // Resolved authoring layers. Subtract the pivot in local metres before
    // placing the mesh. The source and caller's recipe remain immutable.
    struct MeshOverride
    {
        AssetId mesh, texture;
        Material material{};
        std::array<F32, 3> pivot{};
        std::array<F32, 2> uvScale{1, 1};
    };

    [[nodiscard]] auto CookOverrides(std::span<const Byte> source, std::span<const MeshOverride> changes)
        -> Utilities::Expected<std::vector<Byte>, std::string_view>;
}
