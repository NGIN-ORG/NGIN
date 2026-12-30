// An independent editor for the protected bend at Rowan Mere. The host owns
// validation, world publication, persistence and history. Only the handles,
// map and unfinished pointer gesture live here.
#include <NGIN/Editor/Extension.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
    using namespace NGIN::Editor::SDK;
    constexpr U32 Ink = 0xf1f0e5, Dim = 0xb5bcb4, Gold = 0xffb05f, Mint = 0x85e2b9,
                  Alert = 0xff937d, Dark = 0x161b18, Border = 0x495048;

    struct Point
    {
        float x{}, z{};
    };
    struct Box
    {
        float x, y, w, h;
        bool Hit(const Frame& f) const { return f.x >= x && f.x < x+w && f.y >= y && f.y < y+h; }
    };

    auto Field(const Frame& f, const std::string& path) -> std::string_view
    {
        const auto text = f.field(f.context,path.c_str());
        return text ? text : "";
    }

    auto Number(const Frame& f, const std::string& path) -> float
    {
        const auto t = Field(f,path);
        float value{};
        auto [p, ec] = std::from_chars(t.data(),t.data()+t.size(),value);
        if (ec != std::errc{} || p != t.data()+t.size() || !std::isfinite(value)) throw std::invalid_argument("Coordinate");
        return value;
    }

    struct Recipe
    {
        std::string source;
        std::array<Point,3> anchors{};
        Point maple{};
        float protection{}, width{};
        bool available{}, preview{};
        std::array<std::array<float,25>,25> contours{};
    } state;

    enum class Tool { Idle, Map, Scene };
    struct Gesture
    {
        Tool tool{};
        Point candidate{};
        bool blocked{}, missed{};
    } draft;

    void Sync(const Frame& f)
    {
        // The reference scene's first two roads and protection records include
        // the bend. Do not retain borrowed field pointers after this event.
        const char* response = f.Read("scene.landscape.inspect", R"({"limit":2})");
        const std::string_view source = response ? response : "";
        if (state.source == source) return;
        draft = {};
        state = {};
        state.source = source;
        if (Field(f,"/world/id") != R"("9701")") return;
        state.preview = Field(f,"/preview") == "true";
        unsigned found{};
        for (int i = 0; i < 2; ++i)
        {
            auto path = std::format("/routes/items/{}", i);
            if (Field(f,path+"/id") == R"("120")")
            {
                state.width = Number(f,path+"/width");
                for (int p = 0; p < 128; ++p)
                {
                    const auto key = std::format("{}/points/{}",path,p);
                    const auto id = Field(f,key+"/id");
                    if (id.empty()) break;
                    const int at = id == R"("2")" ? 0 : id == R"("3")" ? 1 : id == R"("4")" ? 2 : -1;
                    if (at < 0) continue;
                    state.anchors[at] = {Number(f,key+"/x"),Number(f,key+"/z")};
                    found |= 1u << at;
                }
            }
            path = std::format("/protections/items/{}",i);
            if (Field(f,path+"/id") == R"("9821")")
            {
                state.maple = {Number(f,path+"/x"),Number(f,path+"/z")};
                state.protection = Number(f,path+"/radius");
                found |= 8;
            }
        }
        if (found != 15) return;
        state.available = true;
        for (int row = 0; row <= 24; ++row)
            for (int col = 0; col <= 24; ++col)
            {
                double h{};
                if (f.ground(f.canvas,(col-12)*1.5f,(12-row)*1.5f,&h))
                    state.contours[row][col] = float(h);
            }
    }

    void Label(const Frame& f, Point p, const std::string& text, U32 color)
    {
        f.text(f.canvas,p.x,p.z,text.c_str(),color);
    }

    void Rect(const Frame& f, Box b, U32 color) { f.rect(f.canvas,b.x,b.y,b.w,b.h,color); }
    void Line(const Frame& f, Point a, Point b, U32 color) { f.line(f.canvas,a.x,a.z,b.x,b.z,color); }

    void Ring(const Frame& f, Point p, float radius, U32 color)
    {
        Point previous{p.x+radius,p.z};
        for (int i = 1; i <= 28; ++i)
        {
            const float a = i * .224399475f;
            Point next{p.x+radius*std::cos(a), p.z+radius*std::sin(a)};
            Line(f,previous,next,color);
            previous = next;
        }
    }

    // Display guides are sampled in world space. Only preview decides whether
    // the whole road clears every protected object, including both shoulders.
    auto Bend() -> Point
    {
        return draft.tool != Tool::Idle || draft.blocked ? draft.candidate : state.anchors[1];
    }

    void Trace(const Frame& f, auto project, bool overlay)
    {
        const auto center = Bend();
        const auto tint = draft.blocked ? Alert : state.preview ? Mint : Gold;
        for (auto end : {state.anchors.front(),state.anchors.back()})
        {
            Point previous{};
            bool seen = false;
            for (int i = 0; i <= 24; ++i)
            {
                const auto t = i / 24.f;
                const auto ease = t*t*(3-2*t);
                const auto horizontal = std::abs(end.x-center.x)*2 >= std::abs(end.z-center.z);
                Point position{std::lerp(center.x,end.x,horizontal ? t : ease),
                               std::lerp(center.z,end.z,horizontal ? ease : t)};
                Point pixel;
                if (!project(position,pixel)) { seen = false; continue; }
                if (seen) Line(f,previous,pixel,tint);
                previous = pixel;
                seen = true;
            }
            if (seen) Rect(f,{previous.x-3,previous.z-3,6,6},Ink);
        }
        Point p;
        if (project(center,p))
        {
            Ring(f,p,overlay ? 10.f : 7.f,tint);
            Rect(f,{p.x-3,p.z-3,6,6},tint);
            if (overlay)
            {
                Rect(f,{p.x+14,p.z-11,74,22},Dark);
                Label(f,{p.x+20,p.z-8},"Bend   03",tint);
            }
        }
    }

    bool Screen(const Frame& f, Point p, Point& pixel)
    {
        double xyz[]{p.x,0,p.z};
        float xy[2]{};
        if (!f.ground(f.canvas,p.x,p.z,&xyz[1])) return false;
        xyz[1] += .15;
        if (!f.project(f.canvas,xyz,xy)) return false;
        pixel = {xy[0], xy[1]};
        return true;
    }

    void Stage(const Frame& f, Point p)
    {
        draft = {};
        draft.candidate = p;
        const auto args = std::format(
            R"({{"edits":[{{"operation":"moveAnchor","route":"120","anchor":"3","x":{},"z":{}}}]}})",p.x,p.z);
        draft.blocked = !f.Invoke("scene.landscape.preview",args.c_str());
    }

    auto Layout(const Frame& f) -> Box
    {
        const auto side = std::min({f.width-28,f.height-246,420.f});
        return {(f.width-side)*.5f,66,side,side};
    }

    bool Drag(const Frame& f, Tool tool)
    {
        const auto map = Layout(f);
        const bool scene = tool == Tool::Scene;
        if (f.event == Event::Down)
        {
            if (state.preview || draft.tool != Tool::Idle) return false;
            Point pixel;
            const auto start = Bend();
            if (scene)
            {
                if (!Screen(f,start,pixel) || std::hypot(f.x-pixel.x,f.y-pixel.z) > 16) return false;
            }
            else if (!map.Hit(f)) return false;
            draft = {tool,start};
        }
        if (draft.tool != tool) return false;
        if (f.event == Event::Cancel || f.event == Event::Close)
        {
            draft = {};
            return true;
        }
        if (f.event != Event::Down && f.event != Event::Move && f.event != Event::Up) return false;
        Point candidate;
        if (scene)
        {
            double xyz[3]{};
            draft.missed = !f.pick(f.canvas,f.x,f.y,xyz);
            candidate = {float(xyz[0]),float(xyz[2])};
        }
        else
        {
            draft.missed = !map.Hit(f);
            candidate = {((f.x-map.x)/map.w-.5f)*36, (.5f-(f.y-map.y)/map.h)*36};
        }
        if (!draft.missed)
        {
            const float step = f.modifiers & 1 ? 4.f : 1.f;
            draft.candidate = {std::round(candidate.x*step)/step,std::round(candidate.z*step)/step};
        }
        if (f.event == Event::Up)
        {
            if (draft.missed) draft = {};
            else Stage(f,draft.candidate);
        }
        return true;
    }

    void Map(const Frame& f, Box b)
    {
        const auto scale = b.w/36;
        const auto point = [=](Point p) {
            return Point{b.x+b.w*.5f+p.x*scale,b.y+b.h*.5f-p.z*scale};
        };
        Rect(f,b,0x1b2b26);
        for (int j = 0; j < 24; ++j)
            for (int i = 0; i < 24; ++i)
            {
                const auto& row = state.contours[j];
                const auto& next = state.contours[j+1];
                const auto x = b.x + i*b.w/24, y = b.y + j*b.h/24;
                const float cell = b.w/24;
                // Piecewise-linear one-metre contours across the height grid.
                const float corners[]{row[i],row[i+1],next[i+1],next[i],row[i]};
                const Point points[]{{x,y},{x+cell,y},{x+cell,y+cell},{x,y+cell},{x,y}};
                const auto [low,high] = std::minmax_element(corners,corners+4);
                for (float h = std::ceil(*low); h <= *high && h <= *low+8; h+=1)
                {
                    Point p;
                    bool first = true;
                    for (int k = 0; k < 4; ++k)
                    {
                        if ((corners[k]<h) == (corners[k+1]<h)) continue;
                        const float t = (h-corners[k])/(corners[k+1]-corners[k]);
                        Point q{std::lerp(points[k].x,points[k+1].x,t),std::lerp(points[k].z,points[k+1].z,t)};
                        if (!first) Line(f,p,q,0x406352);
                        p = q;
                        first = !first;
                    }
                }
            }
        for (int i = 1; i < 6; ++i)
        {
            const auto x = b.x+i*b.w/6, y = b.y+i*b.h/6;
            Line(f,{x,b.y},{x,b.y+b.h},0x294338);
            Line(f,{b.x,y},{b.x+b.w,y},0x294338);
        }
        const auto maple = point(state.maple);
        Ring(f,maple,state.protection*scale,Mint);
        Rect(f,{maple.x-2,maple.z-2,4,4},Mint);
        Label(f,{maple.x+14,maple.z-10},"Maple",Mint);
        Trace(f,[&](Point p,Point& projected) {
            if (std::abs(p.x)>18 || std::abs(p.z)>18) return false;
            projected = point(p);
            return true;
        },false);
        Label(f,{b.x+8,b.y+5},"+Z",Dim);
        Line(f,{b.x+8,b.y+b.h-11},{b.x+8+scale*6,b.y+b.h-11},Dim);
        Label(f,{b.x+13+scale*6,b.y+b.h-20},"6 m",Dim);
    }

    bool Panel(const Frame& f) noexcept
    try
    {
        Sync(f);
        const auto paint = f.event == Event::Paint;
        const auto map = Layout(f);
        if (!state.available || map.w < 128)
        {
            if (paint) Label(f,{12,14},state.available ? "Enlarge the panel" : "Open Rowan Mere",Dim);
            return paint;
        }
        if (f.event == Event::Cancel || f.event == Event::Close)
        {
            draft = {};
            return true;
        }
        if (f.event == Event::Key && f.key == 27 && draft.blocked) { draft = {}; return true; }
        if (!paint && Drag(f,Tool::Map)) return true;
        const auto y = map.y + map.h + 13, w = (f.width-34)/2;
        const auto left = Box{14,y+60,w,29}, right = Box{20+w,y+60,w,29};
        const auto button = [&](Box b, const std::string& title, U32 color) {
            Rect(f,b,color);
            Label(f,{b.x+10,b.y+6},title,Ink);
        };
        if (paint)
        {
            const auto p = Bend();
            Label(f,{14,13},"Rowan Mere",Ink);
            Label(f,{14,35},std::format("Road 120    /    {:.1f} m wide",state.width),Dim);
            Map(f,map);
            Label(f,{14,y},std::format("Bend 03    X {:g}    Z {:g} m",p.x,p.z),Ink);
            const auto status = draft.missed ? "Outside terrain" : draft.blocked ? "Blocked by world constraints" :
                state.preview ? "Preview ready" : draft.tool == Tool::Idle ? "Drag the bend or click the map" : "Release to preview";
            Label(f,{14,y+22},status,draft.blocked ? Alert : state.preview ? Mint : Dim);
            button(left,state.preview ? "Cancel" : draft.blocked ? "Reset" : "At maple",Border);
            button(right,state.preview ? "Apply" : "North 9 m",state.preview ? 0x286650 : 0x61513a);
            Label(f,{14,y+104},state.preview ? "Enter to apply    Esc to cancel" : "Shift drag for 25 cm steps",Dim);
        }
        if (f.event != Event::Down || draft.tool != Tool::Idle) return false;
        if (!left.Hit(f) && !right.Hit(f)) return false;
        if (state.preview)
            return f.Invoke(right.Hit(f) ? "scene.landscape.commit" : "scene.landscape.cancel");
        if (left.Hit(f) && draft.blocked) draft = {};
        else Stage(f,{0,right.Hit(f) ? 9.f : 0.f});
        return true;
    }
    catch (...) { draft = {}; return false; }

    bool Handles(const Frame& f) noexcept
    try
    {
        Sync(f);
        if (!state.available) return false;
        if (f.event != Event::Paint) return Drag(f,Tool::Scene);
        Trace(f,[&](Point p,Point& xy) { return Screen(f,p,xy); },true);
        return true;
    }
    catch (...) { draft = {}; return false; }

    constexpr View Views[]{{"spline.route","Road bend",Panel,Open | Inspector},
                           {"spline.handles","Bend handles",Handles,Overlay}};
    constexpr Placement Places[]{{"window/Survey","spline.route.open","Road bend"},
                                 {"toolbar","spline.route.open","Road bend",nullptr,"Edit the protected bend at Rowan Mere"}};
    constexpr Extension Route{.id="spline",.version="1.0.0",.views=Views,.viewCount=2,
                              .placements=Places,.placementCount=2};
}
NGIN_EDITOR_EXTENSION(Route)
