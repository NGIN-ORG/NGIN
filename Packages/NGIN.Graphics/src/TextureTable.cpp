#include <NGIN/Graphics/TextureTable.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <unordered_map>

namespace NGIN::Graphics
{
    namespace Detail
    {
        struct TextureCharge
        {
            std::shared_ptr<std::atomic<std::uint64_t>> counter;
            std::uint64_t bytes;

            TextureCharge(const std::shared_ptr<std::atomic<std::uint64_t>>& total, std::uint64_t size)
                : counter(total), bytes(size)
            {
                *counter += bytes;
            }
            ~TextureCharge() { *counter -= bytes; }
        };

        struct TextureVersion
        {
            Device& device;
            std::vector<Texture> levels;
            QueuePoint ready{};
            std::uint64_t bytes{};
            std::uint32_t firstMip{}, revision{};

            explicit TextureVersion(Device& owner) : device(owner) {}
            ~TextureVersion()
            {
                for (auto texture : levels) (void)device.Destroy(texture);
            }
        };

        struct TexturePool
        {
            struct Slot
            {
                std::shared_ptr<const TextureVersion> version;
                std::uint32_t generation = 1, revision = 0;
                bool allocated = false;
                std::uint64_t lastAccess{};
            };

            static inline std::atomic<std::uint64_t> s_nextId{1};
            const std::uint64_t id = s_nextId++;
            Device& device;
            TextureBudget budget;
            TextureUsage usage{};
            std::uint64_t clock{};
            std::vector<Slot> slots;
            std::vector<std::uint32_t> freeSlots;
            std::shared_ptr<std::atomic<std::uint64_t>> images = std::make_shared<std::atomic<std::uint64_t>>();
            std::shared_ptr<std::atomic<std::uint64_t>> uploads = std::make_shared<std::atomic<std::uint64_t>>();

            TexturePool(Device& owner, TextureBudget limits) : device(owner), budget(limits) {}

            auto Find(TextureId handle) -> Slot*
            {
                if (handle.table != id || handle.slot >= slots.size()) return nullptr;
                auto& slot = slots[handle.slot];
                return slot.allocated && slot.generation == handle.generation ? &slot : nullptr;
            }

            void Drop(Slot& slot)
            {
                if (!slot.version) return;
                --usage.resident;
                usage.publishedBytes -= slot.version->bytes;
                slot.version.reset();
            }
        };
    }

    namespace
    {
        auto Invalid(const char* message, ErrorCode code = ErrorCode::InvalidArgument)
        {
            return std::unexpected(Error{code, message});
        }

        struct Staging
        {
            Device& device;
            Buffer buffer;
            ~Staging() { (void)device.Destroy(buffer); }
        };

        struct Copy
        {
            std::uint64_t offset;
            std::uint32_t pitch, rowBytes, rows;
        };
    }

    auto TextureSnapshot::Ready(std::size_t descriptor) const -> QueuePoint
    {
        return m_versions.at(descriptor)->ready;
    }

    auto TextureSnapshot::Textures() const -> Binding
    {
        if (m_views.size() == 1) return {.mipChain = m_views.front()};
        return {.mipChains = m_views};
    }

    TextureTable::TextureTable(Device& device, TextureBudget budget)
        : m_pool(std::make_unique<Detail::TexturePool>(device, budget)) {}
    TextureTable::~TextureTable() = default;

    auto TextureTable::Reserve() -> Result<TextureId>
    {
        auto& pool = *m_pool;
        std::uint32_t index{};
        if (pool.freeSlots.empty())
        {
            if (pool.slots.size() >= pool.budget.slots)
                return Invalid("Texture table has no free slots", ErrorCode::OutOfMemory);
            index = static_cast<std::uint32_t>(pool.slots.size());
            pool.slots.emplace_back();
        }
        else
        {
            index = pool.freeSlots.back();
            pool.freeSlots.pop_back();
        }
        auto& slot = pool.slots[index];
        slot.allocated = true;
        ++pool.usage.allocated;
        return TextureId{pool.id, index, slot.generation};
    }

    auto TextureTable::Release(TextureId id) -> Result<void>
    {
        auto& pool = *m_pool;
        auto* slot = pool.Find(id);
        if (!slot) return Invalid("Stale or foreign texture ID");
        pool.Drop(*slot);
        slot->allocated = false;
        --pool.usage.allocated;
        if (++slot->generation) pool.freeSlots.push_back(id.slot);
        return {};
    }

    auto TextureTable::Publish(TextureId id, TextureDesc desc, std::uint32_t firstMip,
                               std::span<const std::span<const std::byte>> levels) -> Result<QueuePoint>
    {
        auto& pool = *m_pool;
        auto* slot = pool.Find(id);
        if (!slot) return Invalid("Stale or foreign texture ID");
        const auto count = static_cast<std::uint32_t>(std::bit_width(std::max(desc.width, desc.height)));
        if (!desc.width || !desc.height || firstMip >= count || levels.empty() || levels.size() > count - firstMip ||
            desc.storage || desc.format < Format::RGBA8 || desc.format > Format::RGBA32Float ||
            desc.format == Format::NoColor || desc.format == Format::D32Float)
            return Invalid("Invalid sampled texture upload");
        desc.width = std::max(1u, desc.width >> firstMip);
        desc.height = std::max(1u, desc.height >> firstMip);

        // A packed source never includes native row or subresource alignment.
        std::array<Copy, 32> copies{};
        std::uint64_t payload = 0, staging = 0;
        const auto block = BlockExtent(desc.format);
        for (std::size_t i = 0; i < levels.size(); ++i)
        {
            const auto width = std::max(1u, desc.width >> i), height = std::max(1u, desc.height >> i);
            const auto row = std::uint64_t(1 + (width - 1) / block) * BytesPerBlock(desc.format);
            const auto rows = 1 + (height - 1) / block;
            const auto pitch = (row + 255) & ~std::uint64_t{255};
            if (pitch > UINT32_MAX || staging > UINT64_MAX - 511)
                return Invalid("Texture upload pitch or offset overflow");
            const auto offset = (staging + 511) & ~std::uint64_t{511};
            if (levels[i].size() != row * rows || pitch * rows > UINT64_MAX - offset)
                return Invalid("Texture mip size mismatch or upload overflow");
            copies[i] = {offset, std::uint32_t(pitch), std::uint32_t(row), rows};
            payload += row * rows;
            staging = offset + pitch * rows;
        }

        auto& device = pool.device;
        const auto fits = [&] {
            return payload <= pool.budget.imageBytes - pool.images->load() &&
                   staging <= pool.budget.stagingBytes - pool.uploads->load() && staging <= SIZE_MAX;
        };
        if (!fits())
        {
            if (auto result = device.Collect(); !result) return std::unexpected(result.error());
            if (!fits())
            {
                ++pool.usage.budgetMisses;
                return Invalid("Texture or upload budget exhausted", ErrorCode::OutOfMemory);
            }
        }

        auto version = std::make_shared<Detail::TextureVersion>(device);
        auto textures = device.CreateTextureSet(desc, static_cast<std::uint32_t>(levels.size()));
        if (!textures) return std::unexpected(textures.error());
        version->levels = std::move(*textures);
        const auto charge = std::make_shared<Detail::TextureCharge>(pool.images, payload);
        for (auto level : version->levels) device.Account(level, charge);
        auto buffer = device.CreateBuffer({staging, Memory::Upload, "Texture staging"});
        if (!buffer) return std::unexpected(buffer.error());
        const Staging retirement{device, *buffer};
        device.Account(*buffer, std::make_shared<Detail::TextureCharge>(pool.uploads, staging));
        std::vector<std::byte> packed(static_cast<std::size_t>(staging));
        for (std::size_t i = 0; i < levels.size(); ++i)
        {
            const auto& c = copies[i];
            for (std::uint64_t y = 0; y < c.rows; ++y)
                std::memcpy(packed.data() + c.offset + y * c.pitch, levels[i].data() + y * c.rowBytes, c.rowBytes);
        }
        if (auto result = device.Write(*buffer, 0, packed); !result) return std::unexpected(result.error());

        auto cmd = device.Record(Queue::Graphics, "Publish texture");
        if (!cmd) return std::unexpected(cmd.error());
        for (std::size_t i = 0; i < levels.size(); ++i)
        {
            const auto image = version->levels[i];
            if (auto result = cmd->Barrier(image, Access::Undefined, Access::CopyDest); !result)
                return std::unexpected(result.error());
            if (auto result = cmd->CopyTexture(image, *buffer, copies[i].pitch, true, {}, copies[i].offset); !result)
                return std::unexpected(result.error());
            if (auto result = cmd->Barrier(image, Access::CopyDest, Access::FragmentRead); !result)
                return std::unexpected(result.error());
        }
        auto list = cmd->Close();
        if (!list) return std::unexpected(list.error());
        auto point = device.Submit(std::move(*list));
        if (!point) return std::unexpected(point.error());

        // Publish only after successful submission. Old snapshots and pending
        // readers continue to own their original allocation independently.
        version->ready = *point;
        version->bytes = payload;
        version->firstMip = firstMip;
        version->revision = ++slot->revision;
        pool.Drop(*slot);
        slot->version = std::move(version);
        slot->lastAccess = ++pool.clock;
        pool.usage.publishedBytes += payload;
        ++pool.usage.resident;
        ++pool.usage.uploads;
        return point;
    }

    auto TextureTable::Snapshot(std::span<const TextureId> ids, std::uint32_t descriptors,
                                std::optional<TextureId> fallback) -> Result<TextureSnapshot>
    {
        auto& pool = *m_pool;
        if (ids.empty() || !descriptors || descriptors > pool.device.Info().maxSampledTextures)
            return Invalid("Invalid texture descriptor window");
        auto* substitute = fallback ? pool.Find(*fallback) : nullptr;
        if (fallback && (!substitute || !substitute->version))
            return Invalid("Texture fallback must be resident");
        TextureSnapshot result;
        result.m_entries.reserve(ids.size());
        result.m_views.reserve(descriptors);
        std::unordered_map<Detail::TexturePool::Slot*, std::uint32_t> index;
        for (auto id : ids)
        {
            auto* slot = pool.Find(id);
            if (!slot) return Invalid("Stale or foreign texture ID");
            if (!slot->version) slot = substitute;
            if (!slot) return Invalid("Texture ID has no published version", ErrorCode::InvalidState);
            const auto& version = *slot->version;
            const auto [it, fresh] = index.try_emplace(slot, static_cast<std::uint32_t>(result.m_views.size()));
            if (fresh)
            {
                if (result.m_views.size() == descriptors)
                    return Invalid("Visible textures exceed descriptor window", ErrorCode::OutOfMemory);
                result.m_versions.push_back(slot->version);
                result.m_views.push_back(version.levels);
            }
            result.m_entries.push_back({it->second, version.firstMip,
                                        static_cast<std::uint32_t>(version.levels.size()), version.revision});
        }
        result.m_views.resize(descriptors, result.m_views.front());
        ++pool.clock;
        for (const auto& entry : index) entry.first->lastAccess = pool.clock;
        return result;
    }

    auto TextureTable::Trim(std::uint64_t publishedBytes) -> std::uint32_t
    {
        auto& pool = *m_pool;
        if (pool.usage.publishedBytes <= publishedBytes) return 0;
        std::vector<std::uint32_t> order;
        for (std::uint32_t i = 0; i < pool.slots.size(); ++i)
            if (pool.slots[i].version) order.push_back(i);
        std::ranges::sort(order, [&](auto a, auto b) {
            if (pool.slots[a].lastAccess == pool.slots[b].lastAccess) return a < b;
            return pool.slots[a].lastAccess < pool.slots[b].lastAccess;
        });
        std::uint32_t count = 0;
        for (auto i : order)
        {
            pool.Drop(pool.slots[i]);
            ++count;
            if (pool.usage.publishedBytes <= publishedBytes) break;
        }
        pool.usage.evictions += count;
        return count;
    }

    auto TextureTable::Usage() const -> TextureUsage
    {
        auto stats = m_pool->usage;
        stats.imageBytes = m_pool->images->load();
        stats.stagingBytes = m_pool->uploads->load();
        return stats;
    }
}
