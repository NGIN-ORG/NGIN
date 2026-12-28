Texture2D<float> inputDepth : register(t0);
RWTexture2D<float4> light : register(u1);
RWTexture2D<float> depth : register(u2);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    float value = inputDepth[id.xy];
    light[id.xy] = float4(value, value * 2, value * 3, 1);
    depth[id.xy] = (float(id.x) + 8.0 * float(id.y)) / 64;
}
