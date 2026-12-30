#include "AssetRecipes.hpp"

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Error = std::runtime_error;
        using Assets::Authoring::MaxRecipeBytes;

        auto File(const std::filesystem::path& scene, std::string suffix) -> IO::Path
        {
            auto path = scene;
            path += suffix;
            const auto text = path.generic_u8string();
            return IO::Path(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()));
        }

        auto Contents(const IO::Path& path) -> std::optional<std::string>
        {
            IO::LocalFileSystem files;
            const auto info = files.GetInfo(path);
            if (!info) throw Error("Cannot inspect recipe file");
            if (!info->exists) return {};
            if (info->type != IO::EntryType::File || info->size > MaxRecipeBytes)
                throw Error("Expected a regular recipe file at most 2 MiB");
            auto text = IO::ReadAllText(files, path);
            if (!text) throw Error("Cannot read recipe file");
            return std::string(text->View());
        }

        // Publish a flushed sibling atomically. Exports must be new destinations.
        void Publish(const IO::Path& path, std::span<const Byte> bytes, const std::optional<std::string>& expected = {})
        {
            IO::LocalFileSystem files;
            auto temp = files.CreateTempFile(path.Parent(), "ngin");
            if (!temp) throw Error("Cannot create asset output");
            try
            {
                if (!IO::WriteAllBytes(files, *temp, bytes)) throw Error("Cannot write asset output");
                if (expected && Contents(path) != expected) throw Error("Asset recipes changed on disk");
                const auto result = expected ? files.ReplaceFile(*temp, path) : files.RenameNoReplace(*temp, path);
                if (!result) throw Error("Cannot publish " + std::string(path.Filename()) + ". Check existing files");
            }
            catch (...)
            {
                (void)files.RemoveFile(*temp);
                throw;
            }
        }
    }

    void AssetRecipes::Open(const std::filesystem::path& scene, std::span<const Byte> source)
    {
        m_scene = scene;
        m_original = Contents(File(scene, ".recipes.json"));
        if (m_original) m_book = Assets::Authoring::DecodeRecipes(*m_original);
        m_last = m_saved = Assets::Authoring::EncodeRecipes(m_book);
        Reimport(source);
    }

    void AssetRecipes::Reimport(std::span<const Byte> source)
    {
        m_baked = Assets::Authoring::CookRecipes(source, m_book);
        m_mesh = 0;
        m_diagnostic.clear();
    }

    auto AssetRecipes::View(std::span<const Byte> source) const -> Assets::PackView
    {
        return ValidatePack(m_baked.bytes.empty() ? source : std::span<const Byte>(m_baked.bytes));
    }

    auto AssetRecipes::Get(UInt64 id) const -> const AssetRecipe&
    {
        static const AssetRecipe empty;
        const auto p = m_book.find(id);
        return p == m_book.end() ? empty : p->second;
    }

    auto AssetRecipes::Collision(UInt64 id) const -> const Assets::Collision*
    {
        const auto p = m_baked.proxies.find(id);
        return p == m_baked.proxies.end() ? nullptr : &p->second;
    }

    void AssetRecipes::Set(std::span<const Byte> source, UInt64 id, AssetRecipe recipe)
    try
    {
        auto next = m_book;
        if (!recipe.proxy && !recipe.SurfaceChanged() && recipe.graph.nodes.empty()) next.erase(id);
        else next[id] = std::move(recipe);
        auto text = Assets::Authoring::EncodeRecipes(next);
        if (text == m_last) { m_diagnostic.clear(); return; }
        auto candidate = Assets::Authoring::CookRecipes(source, next);
        m_past.push_back({std::move(m_book), std::move(m_last)});
        if (m_past.size() > 64) m_past.pop_front();
        m_future.clear();
        m_book = std::move(next);
        m_last = std::move(text);
        m_baked = std::move(candidate);
        m_diagnostic.clear();
    }
    catch (const std::exception& e)
    {
        m_diagnostic = e.what();
        throw;
    }

    void AssetRecipes::Step(std::span<const Byte> source, bool forward)
    {
        auto& from = forward ? m_future : m_past;
        auto& to = forward ? m_past : m_future;
        if (from.empty()) throw Error("No more asset edits");
        auto candidate = Assets::Authoring::CookRecipes(source, from.back().book);
        to.push_back({std::move(m_book), std::move(m_last)});
        m_book = std::move(from.back().book);
        m_last = std::move(from.back().text);
        from.pop_back();
        m_baked = std::move(candidate);
        m_diagnostic.clear();
    }

    void AssetRecipes::Save()
    {
        if (!Dirty()) return;
        Publish(File(m_scene, ".recipes.json"), {reinterpret_cast<const Byte*>(m_last.data()), m_last.size()}, m_original);
        m_original = m_last;
        m_saved = m_last;
    }

    void AssetRecipes::Bake(std::span<const Byte> source) const
    {
        const auto pack = View(source);
        std::vector<std::pair<IO::Path, std::vector<Byte>>> files;
        for (const auto& [id, recipe] : m_book)
        {
            if (!recipe.proxy) continue;
            auto encoded = Assets::CookCollision(pack, {id}, recipe.proxy->Options());
            if (!encoded) throw Error(std::string(encoded.error()));
            files.emplace_back(File(m_scene, std::format(".{}.ngcl", id)), std::move(*encoded));
        }
        const auto target = File(m_scene, ".baked.ngap");
        IO::LocalFileSystem local;
        UIntSize completed{};
        try
        {
            for (const auto& [path, bytes] : files) { Publish(path, bytes); ++completed; }
            Publish(target, m_baked.bytes.empty() ? source : std::span<const Byte>(m_baked.bytes));
        }
        catch (...)
        {
            while (completed) (void)local.RemoveFile(files[--completed].first);
            throw;
        }
    }

    auto AssetRecipes::Inspect(UInt64 id, const Assets::MeshView& mesh) const -> const MeshReport&
    {
        if (id == m_mesh && mesh.revision == m_revision) return m_inspection;
        MeshReport report;
        const auto stats = Assets::InspectMesh(mesh);
        if (!stats) throw Error(std::string(stats.error()));
        report.mesh = *stats;
        const auto lod = Assets::BuildMeshlets(mesh);
        if (lod)
        {
            report.meshlets = UInt32(lod->meshlets.Size());
            for (const auto& patch : lod->meshlets)
                report.levels.resize(std::max(report.levels.size(), std::size_t(patch.levelCount)));
            for (const auto& patch : lod->meshlets)
                for (UInt32 i = 0; i < report.levels.size(); ++i)
                {
                    const auto& l = lod->levels[patch.firstLevel + std::min(patch.levelCount - 1, i)];
                    auto& target = report.levels[i];
                    target.triangles += l.indexCount / 3;
                    target.error = std::max(target.error, l.error);
                }
        }
        else report.lodError = std::string(lod.error());
        m_mesh = id;
        m_revision = mesh.revision;
        m_inspection = std::move(report);
        return m_inspection;
    }
}
