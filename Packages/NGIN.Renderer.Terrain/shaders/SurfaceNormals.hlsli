// One RGBA8 target serves both kinds of receivers. Architecture uses
// two octahedra. Alpha codes 192..223 identify the surface and store
// five of the thirteen bits of the material normal. Landscape keeps
// its original XYZ and material tag.
bool IsStone(float tag)
{
    return tag>.75 && tag<.9;
}

float2 FoldOct(float2 v)
{
    return (1-abs(v.yx))*float2(v.x<0?-1:1,v.y<0?-1:1);
}

float2 EncodeOct(float3 v)
{
    v/=max(dot(abs(v),float3(1,1,1)),1e-8);
    return .5+.5*(v.z<0?FoldOct(v.xy):v.xy);
}

float3 DecodeOct(float2 uv)
{
    float2 xy=uv*2-1;
    float z=1-abs(xy.x)-abs(xy.y);
    return normalize(float3(z<0?FoldOct(xy):xy,z));
}

float4 StoneNormals(float3 geometry,float3 material)
{
    uint2 uv=uint2(round(EncodeOct(material)*float2(127,63)));
    uint packed=uv.x|(uv.y<<7);
    return float4(EncodeOct(geometry),float2(packed&255,192+(packed>>8))/255);
}

float3 GeometryNormal(float4 surface)
{
    return IsStone(surface.w)?DecodeOct(surface.xy):surface.xyz*2-1;
}

float3 MaterialNormal(float4 surface)
{
    if(!IsStone(surface.w)) return normalize(surface.xyz*2-1);
    uint packed=uint(round(surface.z*255))|((uint(round(surface.w*255))&31)<<8);
    return DecodeOct(float2(packed&127,packed>>7)/float2(127,63));
}

// Conservative scale-dependent padding for positions reconstructed
// from raster depth. Keep offsets well below the thickness of trim.
float PositionError(float3 p,float distance)
{
    float3 a=abs(p);
    return clamp(.00045+.000012*distance+.0000015*max(a.x,max(a.y,a.z)),.0005,.003);
}
