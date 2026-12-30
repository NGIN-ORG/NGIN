#include "Water.hlsli"
#include "Weather.hlsli"

Texture2D<float4> scene : register(t1);
Texture2D<float> depth : register(t2);
SamplerState linearClamp : register(s3);

float EyeDepth(int2 p)
{
    return 17.6 / (.1 + depth.Load(int3(p,0))*175.9);
}

float2 Screen(float3 view, float2 jitter)
{
    return (view.xy / max(.1,view.z) + jitter) * float2(.5,-.5) + .5;
}

// Reflections use the resolved opaque depth. The material shader supplies
// the bank and sky fallback for disocclusion and off-screen ray segments.
float4 main(RiverPixel i) : SV_Target0
{
    int2 at = int2(i.position.xy);
    float4 c = scene.Load(int3(at,0));
    [branch] if (c.a >= 0) return c;
    c.a = saturate(c.a + 2);
    float z = EyeDepth(at);
    if (z > 55) return c;
    uint w, h;
    depth.GetDimensions(w,h);
    int2 size = int2(w,h);
    float2 uv = i.position.xy / size;
    float3 p = i.eyeTime.xyz + i.ray*z;
    float2 flow = p.xz - float2(.42,-.037) * i.eyeTime.w;
    float2 ripple = flow * float2(3.4,8.5);
    float swell = Grain(ripple*.36 + Grain(ripple.yx*.64));
    float wave = Grain(ripple + swell) + (Grain(ripple.yx*2.37 + i.eyeTime.w*.8) - .5)*.51;
    float3 n = normalize(float3((swell-.5)*.094,1,(wave-.5)*.111));
    float3 v = normalize(i.ray);
    float3 r = reflect(v,n);
    float3 start = float3(((uv-.5)*float2(2,-2) - i.jitter)*z,z);
    float3 step = float3(dot(i.right.xyz,r)/i.right.w, dot(i.up.xyz,r)/i.up.w, dot(i.forward,r));
    float weight = 1 - smoothstep(25,55,z);
    float t = .072 + .008*z;
    float last = 0;
    [loop] for (int j = 0; j < 22; ++j)
    {
        float3 next = start + step*t;
        float2 sampleUV = Screen(next,i.jitter);
        if (next.z < .1 || any(sampleUV >= 1) || any(sampleUV <= 0)) break;
        int2 pixel = int2(sampleUV*size);
        float delta = next.z - EyeDepth(pixel);
        if (delta >= 0 && scene.Load(int3(pixel,0)).a >= 0)
        {
            // Search back to the first visible crossing. Reject rays behind
            // a foreground silhouette, especially the bridge parapet.
            float lo = last, hi = t;
            [unroll] for (int k = 0; k < 4; ++k)
            {
                float mid = .5*(lo+hi);
                float3 q = start+step*mid;
                int2 probe = clamp(int2(Screen(q,i.jitter)*size),0,size-1);
                if (q.z >= EyeDepth(probe) && scene.Load(int3(probe,0)).a >= 0) hi = mid;
                else lo = mid;
            }
            float3 q = start+step*hi;
            sampleUV = Screen(q,i.jitter);
            float dz = q.z - EyeDepth(clamp(int2(sampleUV*size),0,size-1));
            float2 border = min(sampleUV,1-sampleUV);
            float confidence = smoothstep(0,.086,min(border.x,border.y)) * (1-smoothstep(.15,.55+.036*hi,abs(dz)));
            float fresnel = .24 + .71*pow(1-saturate(-dot(n,v)),3.6);
            float3 hit = scene.SampleLevel(linearClamp,sampleUV,0).rgb;
            float3 reflected = hit*float3(.87,.97,1) + float3(.009,.028,.026);
            c.rgb = lerp(c.rgb, reflected, weight * confidence * fresnel);
            break;
        }
        last = t;
        t = t*1.225 + .059;
    }

    // Break the line of contact into little eddies where solid geometry
    // meets the current. Reject unrelated occluders at a different depth.
    float bank = 0;
    int reach = int(clamp(h * .058 / z,1,18));
    [unroll] for (int axis = 0; axis < 4; ++axis)
    {
        int2 delta = axis < 2 ? int2(reach,0) : int2(0,reach);
        int2 pixel = clamp(at + ((axis&1) ? delta : -delta),0,size-1);
        if (scene.Load(int3(pixel,0)).a >= 0)
            bank = max(bank,1-smoothstep(.06,.32,abs(EyeDepth(pixel)-z)));
    }
    float froth = smoothstep(.61,1.12,wave + .39*Grain(flow*21));
    c.rgb += float3(.24,.35,.32) * froth*bank*weight;
    return c;
}
