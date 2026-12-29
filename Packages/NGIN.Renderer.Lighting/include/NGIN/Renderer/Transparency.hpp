#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <algorithm>
#include <functional>
#include <span>

namespace NGIN::Renderer
{
    // One contiguous layer per item. Intersecting surfaces require splitting
    // at the intersection. The caller supplies depth along the sorting axis
    // and binds a premultiplied pipeline with read-only depth in draw().
    template<class Item, class Depth, class Draw>
    [[nodiscard]] auto SortedTransparency(Graphics::CommandRecorder& cmd, Graphics::Texture color,
                                          Graphics::Texture depth, std::span<Item> items,
                                          Depth distance, Draw draw) -> Graphics::Result<void>
    {
        if (items.empty()) return {};
        std::ranges::sort(items, std::greater{}, distance);
        const std::array views{Graphics::ColorAttachment{color, {}, true}};
        if (auto result = cmd.BeginAttachments(views, {depth, 0, true, false, true}); !result)
            return result;
        for (const auto& item : items)
            if (auto result = draw(item); !result) return result;
        return cmd.EndRendering();
    }
}
