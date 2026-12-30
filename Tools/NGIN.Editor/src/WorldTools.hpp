#pragma once

#include <NGIN/Editor/Session.hpp>
#include <NGIN/Scene/Placement.hpp>
#include <array>
#include <optional>
#include <string>

namespace NGIN::Editor
{
    class Controller;
    namespace WorldTools
    {
        enum class Button : UInt64
        {
            Road, River, Lake, Habitat, Why, Shape, Rules, Ground, Classic, Open,
            Draw, Move, Insert, Remove, Next, Kind, Property, Less, More, Keep, Protect, Before, Apply, Cancel, Change
        };

        // The same names drive the dock, tooltips and native command palette.
        struct Tool { std::string_view command, label, tip; };
        inline constexpr Tool Tools[]{
            {"road","Road","Plan a road or edit a bend"},
            {"river","River","Draw a descending channel from source to outlet"},
            {"lake","Lake","Outline a level lake with three or more points"},
            {"habitat","Habitat","Paint a stand, clearing or fern hollow"},
            {"why","Why?","Inspect terrain and tree placement at a point"},
            {"shape","Shape","Sculpt height or paint a material mask"},
            {"rules","Rules","Inspect a habitat rule and edit its inputs"},
            {"ground","Land","Set the base terrain, seed and relief"},
            {"classic","Brushes","Return to brushes and camera keys"},
            {"open","Plan","Work in plan with terrain, routes and habitats"},
            {"draw","New","Start a new path or habitat"},
            {"move","Edit","Drag an anchor or move a habitat centre"},
            {"insert","Insert","Insert a point after the selected anchor"},
            {"remove","Remove","Remove the selected point, habitat or sculpt layer"},
            {"next","Next","Select the next anchor, habitat, layer or rule"},
            {"kind","Type","Cycle the brush, habitat preset or rule graph"},
            {"property","Field","Cycle the property to adjust"},
            {"less","−","Reduce the selected property by one step"},
            {"more","+","Increase the selected property by one step"},
            {"keep","Keep tree","Keep this exact canopy site as a protected tree"},
            {"protect","Protect","Protect the selected scene object and its ground"},
            {"before","Before","Compare the committed landscape with the proposal"},
            {"apply","Apply","Commit all proposed layers as one undo step"},
            {"cancel","Cancel","Discard the proposal without changing history"},
            {"change","Change","Replace a rule with the next compatible operation"}
        };
        inline constexpr std::string_view Operations[]{"Value","Density","Moisture","Falloff","Product","Max","Min","Invert","Threshold","Smoothstep"};

        struct Plan
        {
            bool open{}, before{}, drawing{}, inserting{}, blocked{};
            Button page{Button::Road};
            UInt64 route{}, anchor{}, zone{}, sculpt{}, revision{};
            unsigned field{}, node{};
            Scene::SculptMode brush{Scene::SculptMode::Raise};
            float x{}, z{};
            std::optional<Scene::Landscape> draft;
            std::string issue;
        };

        struct Readout
        {
            std::string title, detail, parameter;
            std::array<Button,4> actions{Button::Draw,Button::Move,Button::Insert,Button::Next};
            unsigned count{4};
        };

        struct RuleRows
        {
            const Scene::Zone* zone{};
            UIntSize active{}, first{}, end{};
            float pitch{}, top{};
            explicit RuleRows(const Plan& plan, const Scene::DirectedWorld& world, float size)
            {
                if (size < 176 || plan.page != Button::Rules) return;
                for (const auto& z : world.zones)
                    if (z.id == plan.zone && z.rules.Size())
                    {
                        zone = &z;
                        active = plan.node % z.rules.Size();
                        const auto rows = std::clamp(UIntSize((size-48)/41), UIntSize(2), UIntSize(8));
                        first = (active/rows)*rows;
                        end = std::min(first+rows, z.rules.Size());
                        pitch = std::min(57.f,(size-48)/(end-first));
                        top = 36 + (size-48 - pitch*(end-first))*.5f;
                        break;
                    }
            }
        };

        auto Read(const Controller& app) -> Readout;
        auto Base(const Controller& app, const Scene::Landscape& land, float x, float z) -> float;
        auto Sample(const Controller& app, const Scene::Landscape& land, float x, float z,
                    float* elevation = nullptr) -> Scene::Surface;
        auto Cause(const Scene::Surface& s) -> std::string_view;
        auto Protect(const Session& doc, const Scene::Landscape& land, UInt64 id, bool fixed, float radius)
            -> std::optional<Scene::Protection>;
        auto Keep(Scene::Landscape& land, int x, int z, UInt64 id, float radius) -> std::string_view;
        auto Issue(const Scene::Landscape& land) -> std::string;
        inline auto Side(float w, float h) -> float { return std::min(w, h - 306); }
    }
}
