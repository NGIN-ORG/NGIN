// Scalar members preserve the pack's 20-byte vertex stride in both APIs.
struct Vertex
{
    float x, y, z, u, v;
};

struct Transform
{
    row_major float4x4 value;
};

StructuredBuffer<Vertex> vertices : register(t0);
StructuredBuffer<Transform> transforms : register(t1);

float4 RelativePosition(Vertex v, uint instance)
{
    return mul(transforms[instance + 1].value, float4(v.x, v.y, v.z, 1));
}

float4 Project(float4 relative)
{
    return mul(transforms[0].value, relative);
}
