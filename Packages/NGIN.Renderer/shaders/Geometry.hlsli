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
    // Affine XYZ occupies three rows. The fourth row carries the material.
    return float4(mul(transforms[instance + 1].value, float4(v.x, v.y, v.z, 1)).xyz, 1);
}

float4 InstanceMaterial(uint instance)
{
    return transforms[instance + 1].value[3];
}

float4 Project(float4 relative)
{
    return mul(transforms[0].value, relative);
}
