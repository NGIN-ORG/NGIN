// Both inputs estimate the same incident diffuse irradiance divided by pi.
// Interpolate in linear light before albedo, direct illumination and grading.
float3 HybridLight(float3 probe,float3 patch,float confidence,float detail)
{
    // A probe across a thin partition can be many times brighter than
    // adjacent patches on this side. Bound its energy without shifting hue.
    const float3 luma=float3(.2126,.7152,.0722);
    float surfaceY=dot(patch,luma);
    float probeY=dot(probe,luma);
    float ceiling=1.28*surfaceY+.003;
    float3 bounded=probe*min(1,ceiling/max(.0001,probeY));
    float w=detail*smoothstep(0,.5,confidence);
    return lerp(lerp(probe,bounded,saturate(detail*4)),patch,w);
}
