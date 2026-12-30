Texture2D<float4> radiance : register(t0);
Texture2D<float4> history : register(t1);
Texture2D<float4> motion : register(t2);
Texture2D<float4> priorMotion : register(t3);
SamplerState imageSampler : register(s4);

float4 main(float4 at : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    int2 pixel = int2(at.xy);
    float4 color = radiance.Load(int3(pixel,0));
    float4 delta = motion.Load(int3(pixel,0));
    float2 oldUV = uv + delta.xy;
    if (delta.z < .1 || any(oldUV <= 0) || any(oldUV >= 1)) return color;
    uint w, h;
    motion.GetDimensions(w,h);
    int2 size = int2(w,h);
    float priorZ = priorMotion.Load(int3(min(int2(oldUV * size),size-1),0)).w;
    if (abs(priorZ - delta.z) > .027 + .018 * delta.z) return color;

    // Clamp all channels, including the sun-shaft signal, to this frame's
    // local range. Favour the current frame at large screen velocities and
    // on transient highlights that have no matching geometry motion.
    float4 lo = color, hi = color;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            float4 c = radiance.Load(int3(clamp(pixel + int2(x,y), 0, size-1),0));
            lo = min(lo,c);
            hi = max(hi,c);
        }
    float4 old = history.SampleLevel(imageSampler, oldUV, 0);
    float velocity = length(delta.xy * size);
    float contrast = length(old.rgb - color.rgb) / (1 + length(color.rgb));
    float retain = lerp(.82,.43,saturate(velocity / 23));
    retain *= 1 - .73 * smoothstep(.3,1.15,contrast);
    return lerp(color, clamp(old, lo, hi), retain);
}
