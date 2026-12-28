#include <NGIN/Editor/Preview.hpp>

#include <cmath>
#include <new>

namespace
{
    using namespace NGIN;
    namespace G = Graphics;

    struct Context
    {
        G::Device& device;
        G::QueuePoint last{};
        UInt64 object{};
    };

    auto Create(G::Device& device, G::Format, void*& output) noexcept -> const char*
    {
        output = new (std::nothrow) Context{device};
        return output ? nullptr : "Failed to allocate provider fixture";
    }

    auto Draw(void* handle, const Editor::PreviewFrame& frame) noexcept -> const char*
    try
    {
        auto& context = *static_cast<Context*>(handle);
        const auto [x,y,z] = frame.forward;
        if (std::abs(x*x + y*y + z*z - 1) > 1e-8 || !(frame.tanHalfFov > 0) || !std::isfinite(frame.seconds) ||
            !frame.viewWidth || !frame.viewHeight || frame.left + frame.viewWidth > frame.width ||
            frame.top + frame.viewHeight > frame.height || !frame.snapshot.objects.Size() || !frame.landscape.Valid())
            return "Invalid host frame";
        // Encode the camera orientation directly in RGB. A host that
        // silently keeps the first camera will fail the image comparison.
        auto cmd = context.device.Record();
        if (!cmd || !cmd->Barrier(frame.target, G::Access::ColorAttachment, G::Access::ColorAttachment) ||
            !cmd->BeginRendering(frame.target, {{F32(.5 + .5*x), F32(.5 + .5*y), F32(.5 + .5*z), 1}}) ||
            !cmd->EndRendering()) return "Unable to draw provider fixture";
        auto list = cmd->Close();
        if (!list) return "Unable to close provider fixture";
        auto point = context.device.Submit(std::move(*list));
        if (!point) return "Unable to submit provider fixture";
        context.last = *point;
        context.object = frame.snapshot.objects[0].id;
        if (frame.diagnostics)
        {
            frame.diagnostics->cells = 1;
            frame.diagnostics->trees = frame.landscape.trees.Size();
        }
        else if (frame.view != Editor::PreviewView::Lit) return "Diagnostic view without active inspector";
        return nullptr;
    }
    catch (...) { return "Provider fixture raised an exception"; }

    void Destroy(void* handle) noexcept
    {
        auto* context = static_cast<Context*>(handle);
        if (context->last.value) (void)context->device.Wait(context->last);
        delete context;
    }

    auto Height(float x, float z, const Scene::Landscape& landscape) noexcept -> float
    {
        return landscape.Sample(x, z).raise;
    }

    auto Pick(void* handle, const Editor::PreviewRay& ray, Editor::PreviewHit& hit) noexcept -> bool
    {
        const auto [x,y,z] = ray.direction;
        if (std::abs(x*x + y*y + z*z - 1) > 1e-8) return false;
        hit.object = static_cast<Context*>(handle)->object;
        hit.position = ray.origin;
        return true;
    }
}

extern "C"
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
auto NGIN_GetPreviewProvider() noexcept -> const NGIN::Editor::PreviewProvider*
{
    using NGIN::Editor::PreviewProvider;
    static constexpr PreviewProvider provider{PreviewProvider::Version, Create, Draw, Destroy, Height, Pick};
    return &provider;
}
