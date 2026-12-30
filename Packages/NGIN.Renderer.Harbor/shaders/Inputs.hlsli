#include "Camera.hlsli"
struct Vertex
{
    float3 position;
    float u;
    float3 normal;
    float v;
    float3 tint;
    uint surface;
    float3 boatPivot;
    float boatPhase;
};
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Vertex> mesh : register(t1);

// Each gull stores a phase in u and distance along the wing in v. Keep
// reflected and shadow geometry synchronized with the camera-facing pass.
void Animate(inout Vertex vertex, float time)
{
    if (vertex.surface == 12)
    {
        float phase = time * 0.55 + vertex.u * 0.42;
        vertex.position += float3(1.9 * sin(phase), 0.32 * sin(phase * 2.0), 0.9 * cos(phase));
        vertex.position.y += vertex.v * (sin(time * 5.2 + vertex.u * 3.1) * 0.13 + 0.015);
    }
    else if (vertex.boatPhase > 0)
    {
        float phase = time * 1.256637 + vertex.boatPhase;
        float s, c;
        sincos(0.024 * sin(phase) + 0.009 * sin(2 * phase), s, c);
        float2x2 rotation = float2x2(c, -s, s, c);
        vertex.position.xy = vertex.boatPivot.xy + mul(rotation, vertex.position.xy - vertex.boatPivot.xy);
        vertex.position.y += 0.052 * sin(phase + 0.4);
        vertex.normal.xy = mul(rotation, vertex.normal.xy);
    }
}
