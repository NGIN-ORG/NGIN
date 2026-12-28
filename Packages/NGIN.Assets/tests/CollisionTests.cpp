#include <NGIN/Assets/Collision.hpp>
#include <NGIN/IO/FileView.hpp>
#include "../src/Format.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;
    using Kind = CollisionKind;
    using V = Math::Vector3F;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Near(float actual, float expected) -> bool { return std::abs(actual-expected) < 1e-5f; }

    template<class T>
    auto Require(Utilities::Expected<T,std::string_view> result) -> T
    {
        if (!result) throw std::runtime_error(std::string(result.error()));
        return std::move(result).value();
    }

    struct Arch
    {
        // One closed connected mesh. Partitioning disconnected islands alone
        // cannot preserve the two-metre opening in this shape.
        std::vector<V> vertices;
        std::vector<UInt32> indices;

        Arch()
        {
            for (float z : {.3f,-.3f})
                for (auto p : {V{-2,0,z},V{-1,0,z},V{-1,2,z},V{1,2,z},V{1,0,z},V{2,0,z},V{2,3,z},V{-2,3,z}})
                    vertices.push_back(p);
            for (auto i : {0,1,2, 2,7,0, 2,3,7, 3,6,7, 3,4,5, 5,6,3}) indices.push_back(i);
            for (int i = 17; i >= 0; --i) indices.push_back(indices[i] + 8);
            for (UInt32 i = 0; i < 8; ++i)
            {
                const auto j = (i+1)%8;
                for (auto k : {i,i+8,j+8, j+8,j,i}) indices.push_back(k);
            }
        }

        auto Geometry() const -> IndexedGeometry { return {vertices,indices}; }
    };

    auto Traverse(const Collision& model, float x) -> CollisionQuery
    {
        return SweepCapsule(model, V{x,.25f,2},V{x,1.65f,2}, .22f, V{0,0,-4});
    }

    void Opening()
    {
        const Arch arch;
        const auto info = Require(InspectMesh(arch.Geometry()));
        Check(info.vertices == 16 && info.triangles == 28 && info.degenerateTriangles == 0 &&
              !info.inconsistentEdges && !info.nonManifoldEdges && !info.boundaryEdges &&
              info.suggested == Kind::Compound, "Arch topology");
        const auto convex = Require(BuildCollision(arch.Geometry(), {.kind=Kind::Hull, .moving=true}));
        Check(convex.shapes.size() == 1 && convex.stats.vertices == 8 && convex.stats.triangles == 12 &&
              convex.stats.fitError > .1f && Traverse(convex,0).has_value(), "One hull should close the opening");
        Check(!BuildCollision(arch.Geometry(), {.kind=Kind::Hull,.maxVertices=7}), "Exceeded hull budget");
        Check(!BuildCollision(arch.Geometry(), {.kind=Kind::Compound,.maxHulls=2}), "Silently bridged the arch");
        for (auto kind : {Kind::Triangles,Kind::Compound})
        {
            for (float mirror : {1.f,-1.f})
            {
                const auto model = Require(BuildCollision(arch.Geometry(), {.kind=kind, .moving=kind==Kind::Compound,
                                                                            .scale=V{mirror,1,1}}));
                if (kind == Kind::Compound) Check(model.shapes.size() == 3, "Arch must split into three hulls");
                else
                {
                    const auto& s = model.shapes[0];
                    const V p = s.vertices[s.indices[0]], q = s.vertices[s.indices[1]], r = s.vertices[s.indices[2]];
                    Check(Math::Cross(q-p,r-p).Z() > 0, "Mirrored mesh reversed winding");
                }
                Check(!Traverse(model,0), "Cannot traverse opening");
                const auto contact = Traverse(model,-1.5f);
                Check(contact && Near(contact->fraction,.37f) && Near(contact->point.Z(),.3f) &&
                      Near(contact->normal.Z(),1.f), "Wrong upright sweep contact");
                Check(!Raycast(model,V{0,1,2},V{0,0,-4}), "Ray hit interior opening");
                const auto underside = Raycast(model,V{0,1,0},V{0,2,0});
                Check(underside && Near(underside->fraction,.5f) && Near(underside->normal.Y(),-1.f),
                      "Missing lintel contact");
                const auto reverse = Raycast(model,V{1.5f,1,-2},V{0,0,4});
                Check(reverse && Near(reverse->fraction,.425f) && Near(reverse->normal.Z(),-1.f),
                      "Reverse traversal missed arch");
            }
        }
        Check(!BuildCollision(arch.Geometry(), {.kind=Kind::Triangles,.moving=true}), "Accepted a moving triangle body");
    }

    void Queries()
    {
        const auto rail = CollisionBox(V{-.01f,0,-1},V{.01f,3,1});
        const auto fast = SweepCapsule(rail,V{-3,.2f,0},V{-3,1.7f,0},.2f,V{1500,0,0});
        Check(fast && Near(fast->fraction,2.79f/1500) && Near(fast->normal.X(),-1), "Thin rail tunnelling");
        Check(!Raycast(rail,V{-3,.2f,0},V{1,0,0}),"Infinite ray");
        Check(!SweepCapsule(rail,V{.2f,.2f,1.19f},V{.2f,1.7f,1.19f},.2f,V{0,.1f,0}),"Box corner false positive");
        Check(!Raycast(rail,V{1,0,0},V{INFINITY,0,0}),"Non-finite ray");
        Check(!SweepCapsule(rail,V{},V{},-.5f,V{}),"Negative query radius");
        const auto overlap = Raycast(rail,V{0,.5f,0},V{});
        Check(overlap && overlap->fraction == 0 && Near(Math::Length(overlap->normal),1),"No initial overlap");

        const auto log = CollisionCapsule(V{-2,.7f,0},V{2,.7f,0},.3f);
        const V step{0,0,-1}, movement{0,0,2};
        const auto moving = SweepCapsule(log,V{0,.2f,2},V{0,1.6f,2},.2f,step-movement);
        Check(moving && Near(moving->fraction,.5f) && Near(moving->point.Z(),.3f),"Moving log relative sweep");
        const auto end = Raycast(log,V{-4,.7f,0},V{4,0,0});
        Check(end && Near(end->fraction,.425f) && end->normal.X() < -.99f,"Rounded log end");
        const auto sphere = CollisionSphere(V{1,0,0},1);
        const auto grazing = Raycast(sphere,V{-1,1,0},V{4,0,0});
        Check(grazing && std::abs(grazing->fraction-.5f) < .0001f,"Grazing sphere ray");
        Check(!Raycast(sphere,V{-1,1.001f,0},V{4,0,0}),"Ray outside sphere");

        Collision model{{sphere,log,rail}};
        model.shapes[2].trigger = true;
        model.shapes[1].layer = 4;
        const auto nearest = Raycast(model,V{-3,.7f,0},V{6,0,0});
        Check(nearest && nearest->shape == 1, "Nearest part");
        const auto trigger = Raycast(model,V{-3,.7f,0},V{6,0,0},{.layerMask=1,.includeTriggers=true});
        Check(trigger && trigger->shape == 2, "Trigger filtering");
        model.shapes[2].enabled = false;
        Check(!Raycast(model,V{-3,.7f,0},V{6,0,0},{.layerMask=2,.includeTriggers=true}), "Layer filtering");

        const auto rotated = Require(TransformCollision(model,Math::AffineMatrix3D{0,-1,0,2, 1,0,0,0, 0,0,1,0}));
        Check(rotated.shapes[2].kind == Kind::Hull && rotated.shapes[1].layer == 4 &&
              Near(rotated.shapes[0].a.X(),2) && Near(rotated.shapes[0].a.Y(),1) &&
              Near(rotated.shapes[0].radius,1),"Rotate shape instances");
        const auto scaled = Require(TransformCollision(model,Math::AffineMatrix3F{-2,0,0,1, 0,1,0,0, 0,0,1,0}));
        Check(Near(scaled.shapes[0].radius,2) && Near(scaled.shapes[0].a.X(),-1),"Nonuniform sphere scale");
        Check(!TransformCollision(model,Math::AffineMatrix3D{0,0,0,0, 0,1,0,0, 0,0,1,0}),"Singular transform");
    }

    void Fit()
    {
        Arch arch;
        for (auto kind : {Kind::Box,Kind::Sphere,Kind::Capsule})
        {
            const auto collision = Require(BuildCollision(arch.Geometry(),{.kind=kind,.layer=8,.trigger=true}));
            const auto& s = collision.shapes[0];
            Check(s.kind == kind && s.layer == 8 && s.trigger && collision.stats.bytes >= sizeof(CollisionShape),
                  "Primitive metadata");
            for (auto vertex : arch.vertices)
                Check(Raycast(s,vertex,V{},{.includeTriggers=true}).has_value(),"Primitive missed a source point");
        }
        Check(!BuildCollision(arch.Geometry(),{.scale=V{0,1,1}}),"Collapsed scale");
        Check(!BuildCollision(arch.Geometry(),{.kind=Kind::Custom}),"Empty custom recipe");
        arch.indices.pop_back();
        Check(!BuildCollision(arch.Geometry()),"Partial triangle");
        arch.indices.push_back(90);
        Check(!BuildCollision(arch.Geometry()) && !InspectMesh(arch.Geometry()),"Bad index");
        arch.indices.back() = arch.indices[arch.indices.size()-2];
        Check(!BuildCollision(arch.Geometry()) && Require(InspectMesh(arch.Geometry())).degenerateTriangles == 1,
              "Collapsed triangle");
        arch.vertices[0][0] = NAN;
        Check(!BuildCollision(arch.Geometry()),"Non-finite point");
    }

    void SupportAndTransport()
    {
        std::vector<V> points;
        std::vector<UInt32> indices;
        // All 48 samples are extreme, even though their input connectivity
        // is an open fan. A point-cloud placeholder would miss closed faces.
        for (UInt32 i = 0; i < 48; ++i)
        {
            const double y = (2.*i+1)/48.-1, angle = 2.39996323*i;
            const auto radius = std::sqrt(1-y*y);
            points.emplace_back(F32(radius*std::cos(angle)),F32(y),F32(radius*std::sin(angle)));
            if (i >= 2) indices.insert(indices.end(), {0,i-1,i});
        }
        const auto sphere = Require(BuildCollision(IndexedGeometry{points,indices},{.kind=Kind::Hull}));
        Check(sphere.stats.vertices == 48 && sphere.stats.triangles == 92, "Lost extreme points");
        const auto& hull = sphere.shapes[0];
        const auto topology = Require(InspectMesh(IndexedGeometry{hull.vertices,hull.indices}));
        Check(!topology.boundaryEdges && !topology.nonManifoldEdges && !topology.inconsistentEdges,
              "Hull does not form a closed oriented solid");
        const auto inside = Raycast(sphere,V{},V{});
        Check(inside && inside->fraction == 0,"Missed interior ray origin");
        for (auto v : points)
        {
            const auto hit = Raycast(sphere,v*2.f,-v*2.f);
            Check(hit && Near(hit->fraction,.5f),"Ray missed extreme vertex");
        }
        const Collision gate{{CollisionBox(V{-1,-.04f,-.1f},V{1,.04f,.1f})}};
        for (int step = 0; step < 90; ++step)
        {
            const auto c = std::cos(step*.01745), s = std::sin(step*.01745);
            const Math::AffineMatrix3D matrix{c,-s,0,9, s,c,0,1.3, 0,0,1,-11};
            const auto moved = Require(TransformCollision(gate,matrix));
            const auto hit = Raycast(moved,V{9,1.3f,-9},V{0,0,-4});
            Check(hit && Near(hit->fraction,.475f), "Ray missed rotated gate");
        }
    }

    void Stored(const char* original, const char* changed)
    {
        IO::FileView first, second;
        Check(first.Open(IO::Path(original)) && second.Open(IO::Path(changed)), "Cannot map collision fixtures");
        const auto pack = Require(PackView::Open(first.Data()));
        const auto edited = Require(PackView::Open(second.Data()));
        constexpr AssetId id{102};
        auto tree = *pack.Mesh(id);
        const auto info = Require(InspectMesh(tree));
        Check(info.vertices == 13 && info.uvDegenerates == info.triangles &&
              info.bytes == tree.vertices.size()+tree.indices.size(), "Packed inspection");
        tree.vertices = tree.vertices.subspan(1);
        Check(!InspectMesh(tree) && !BuildCollision(tree), "Mis-sized mesh view");
        const auto flat = *pack.Mesh({101});
        Check(!BuildCollision(flat,{.kind=Kind::Hull}) && Require(InspectMesh(flat)).suggested == Kind::Triangles,
              "Flat convex input");
        for (auto kind : {Kind::Box,Kind::Sphere,Kind::Capsule,Kind::Hull,Kind::Compound,Kind::Triangles})
        {
            const CollisionOptions options{.kind=kind};
            const auto bytes = Require(CookCollision(pack,id,options));
            Check(Require(CookCollision(pack,id,options)) == bytes, "Non-deterministic cook");
            Check(!ReadCollision(edited,id,bytes) && !ReadCollision(pack,{101},bytes), "Accepted stale collision");
            Check(!CookCollision(pack,{9999},options), "Accepted missing source");
            const auto decoded = Require(ReadCollision(pack,id,bytes));
            const auto direct = Require(BuildCollision(*pack.Mesh(id),options));
            Check(decoded.stats.vertices == direct.stats.vertices && decoded.stats.triangles == direct.stats.triangles &&
                  decoded.shapes.size() == direct.shapes.size(), "Geometry count changed on reload");
            for (float height : {.2f,1.3f,2.4f,3.8f})
            {
                const auto a = Raycast(decoded,V{0,height,-4},V{0,0,8});
                const auto b = Raycast(direct,V{0,height,-4},V{0,0,8});
                Check(bool(a)==bool(b) && (!a || (a->fraction==b->fraction && a->normal==b->normal)),
                      "Decoded contacts diverged");
            }
            auto corruption = bytes;
            for (UIntSize i = 0; i < bytes.size(); ++i)
            {
                Check(!ReadCollision(pack,id,std::span<const Byte>(bytes).first(i)), "Accepted truncated data");
                corruption[i] ^= Byte{1};
                Check(!ReadCollision(pack,id,corruption), "Accepted damaged sidecar");
                corruption[i] ^= Byte{1};
            }
            const auto corrupt = [&](UIntSize index) {
                auto copy = bytes;
                copy[index] = Byte{0xff};
                const auto checksum = Format::Checksum(std::span<const Byte>(copy).subspan(12));
                std::memcpy(copy.data()+8,&checksum,sizeof(checksum));
                Check(!ReadCollision(pack,id,copy),"Accepted malformed sidecar with repaired checksum");
            };
            corrupt(28); // part count
            corrupt(36); // shape tag
            corrupt(52); // flags
            if (kind == Kind::Triangles || kind == Kind::Hull) corrupt(bytes.size()-1);
        }

        // A locked portal is independent of render-mesh coordinates and order.
        std::array parts{CollisionBox(V{-2,0,-.3f},V{-1,3,.3f}), CollisionBox(V{1,0,-.3f},V{2,3,.3f}),
                         CollisionBox(V{-1,2,-.3f},V{1,3,.3f})};
        parts[0].id = 9007199254741021ULL;
        parts[1].id = 42;
        parts[2].id = 98;
        const CollisionOptions custom{.kind=Kind::Custom,.moving=true,.custom=parts};
        for (const auto& source : {pack,edited})
        {
            const auto bytes = Require(CookCollision(source,id,custom));
            const auto reimport = Require(ReadCollision(source,id,bytes));
            Check(!Traverse(reimport,0) && Traverse(reimport,1.4f) &&
                  reimport.shapes.front().id == parts[0].id, "Reimport lost locked opening");
        }
        parts[1].id = parts[0].id;
        Check(!CookCollision(pack,id,custom),"Duplicated proxy id");
        parts[1] = Require(BuildCollision(flat,{.kind=Kind::Triangles})).shapes.front();
        Check(!CookCollision(pack,id,custom),"Moving compound contained static triangles");
    }
}

int main(int argc, char** argv)
try
{
    if (argc != 3) return 2;
    Opening();
    Queries();
    Fit();
    SupportAndTransport();
    Stored(argv[1],argv[2]);
    std::cout << "Checked arch opening, moving log, thin rail, transforms, cook, reload and contacts.\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
