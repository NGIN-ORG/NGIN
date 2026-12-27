Texture2D<float> reversed : register(t0);
Texture2D<float4> color : register(t1);
SamplerState nearest : register(s2);
RWStructuredBuffer<float2> tiles : register(u3);

[numthreads(8, 8, 1)]
void main(uint2 tile : SV_DispatchThreadID)
{
    uint width, height;
    reversed.GetDimensions(width, height);
    const uint2 size = uint2(width, height);
    const uint2 first = 2 * tile;
    if (any(first >= size)) return;
    const uint2 last = min(first + 1, size - 1);
    const float top = min(reversed.Load(int3(first, 0)), reversed.Load(int3(last.x, first.y, 0)));
    const float bottom = min(reversed.Load(int3(first.x, last.y, 0)), reversed.Load(int3(last, 0)));
    const float farthest = min(top, bottom);
    const float green = color.SampleLevel(nearest, (first + 0.5) / size, 0).g;
    tiles[tile.y * ((width + 1) / 2) + tile.x] = float2(farthest, green);
}
