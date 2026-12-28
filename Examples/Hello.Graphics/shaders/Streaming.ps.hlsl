Texture2D<float4> pages[4] : register(t1);
SamplerState nearestFilter : register(s5);

float4 main(float4 at : SV_Position, nointerpolation uint4 ids : TEXCOORD0) : SV_Target0
{
    uint id = ids[uint(at.x) & 3];
    float lod = at.x >= 4 ? 1 : 0;
    float2 uv = float2(0.25, 0.25);
#ifdef NGIN_OPENGL
    // GLSL sampler arrays require dynamically uniform indices.
    if (id == 0) return pages[0].SampleLevel(nearestFilter, uv, lod);
    if (id == 1) return pages[1].SampleLevel(nearestFilter, uv, lod);
    if (id == 2) return pages[2].SampleLevel(nearestFilter, uv, lod);
    return pages[3].SampleLevel(nearestFilter, uv, lod);
#else
    return pages[NonUniformResourceIndex(id)].SampleLevel(nearestFilter, uv, lod);
#endif
}
