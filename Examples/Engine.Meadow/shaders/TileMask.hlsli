Texture2D<float4> leafAtlas : register(t12);
Texture2D<float4> bladeAtlas : register(t13);

// Each family partitions [0,1) recursively. A sample belongs to exactly
// one representation, including during simultaneous nested transitions.
void TileMask(float2 pixel,float2 interval)
{
    float value=frac(52.982 * frac(dot(floor(pixel),float2(.06711056,.00583715))));
    if(value<interval.x || value>=interval.y) discard;
}
