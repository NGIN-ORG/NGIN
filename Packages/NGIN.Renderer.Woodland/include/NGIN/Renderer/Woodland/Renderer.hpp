#pragma once

#include "Frame.hpp"
#include "DiagnosticFormat.hpp"
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Memory/SmartPointers.hpp>
#include <stdexcept>
#include <optional>

namespace NGIN::Renderer::Woodland
{
    namespace G = NGIN::Graphics;

    template <class T> auto Require(G::Result<T> result) -> T
    {
        if (!result)
            throw std::runtime_error(result.error().message + " (" + std::to_string(result.error().nativeCode) + ")");
        return std::move(result).value();
    }

    struct Geometry;

    struct Image
    {
        unsigned width, height, visibleGroups;
        NGIN::Containers::Vector<unsigned char> rgba;
        unsigned hiddenGroups{};
    };

    class Renderer
    {
      public:
        Renderer(G::Device &, unsigned shadowSize, bool requestMesh = false, bool hiz = false, bool taa = false,
                 bool diagnostics = false);
        ~Renderer();
        void SetStreamWorkers(unsigned count);
        void FreezeStream();
        void Load(const Geometry &, bool probes = false, std::optional<Vec3> firstCut = {});
        auto UpdateLandmarks(const Geometry &) -> bool;
        void Present(const Frame &, const G::AcquiredImage &);
        void Preview(const Frame &, const G::AcquiredImage &, G::Rect region);
        auto Capture(const Frame &, unsigned width, unsigned height) -> Image;
        void WriteDiagnostics(const Frame &, unsigned width, unsigned height, const char* directory,
                              const std::array<Diagnostics::Camera, Diagnostics::Shots.size()>& cameras);
        auto Resident() const -> Residency;
        auto MeshPath() const -> bool;
        auto PyramidBytes() const -> std::uint64_t;
        auto TemporalBytes() const -> std::uint64_t;
        auto ProbeBytes() const -> std::uint64_t;
        auto ProbeBakeNs() const -> std::uint64_t;
        void ResetHistory();
        void VerifyHdr(const Frame &, unsigned width, unsigned height);
        void Drain();

      private:
        struct Impl;
        NGIN::Memory::Scoped<Impl> m_impl;
    };
}
