float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0,
            nointerpolation float4 color : TEXCOORD1, nointerpolation uint2 mask : TEXCOORD2) : SV_Target
{
    uint2 pixel = min(uint2(uv * float2(5, 7)), uint2(4, 6));
    uint bit = pixel.x * 7 + pixel.y;
    float coverage = float(((bit < 32 ? mask.x : mask.y) >> (bit & 31)) & 1);
    return color * coverage;
}
