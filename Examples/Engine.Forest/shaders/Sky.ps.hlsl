#include "Weather.hlsli"

float Ridge(float2 bearing, float layer)
{
    float2 p = bearing * (4 + 2.7 * layer) + 35 * layer;
    float fold = 1 - abs(Grain(p) * 2 - 1);
    float crag = Grain(3.43*p) + .47 * Grain(p * 8.52) + .21 * Grain(p * 21.63);
    return (fold * .099 + crag * .092 + .042 + .023*Grain(55*p)) * (1 - layer * .45);
}

float4 main(float4 position : SV_Position, float3 direction : TEXCOORD0, nointerpolation float4 sunDay : TEXCOORD1) : SV_Target0
{
    float3 ray = normalize(direction);
    float sun = saturate(dot(ray,sunDay.xyz));
    float day = sunDay.w;
    float3 sky = SkyColor(ray, sunDay.xyz, day);
    float3 mist = Mist(day,ray,sunDay.xyz);
    float3 light = lerp(float3(1,.31,.095),float3(1,.84,.61),day);
    if (ray.y > .025)
    {
        float2 p = ray.xz * (2.6 / (ray.y + .26));
        float wisp = Grain(p + Grain(p * .51)) + .44 * Grain(2.23*p) + .18 * Grain(p * 5.37)
                   + .088 * Grain(p * 10) + .032 * Grain(p*24);
        float cloud = smoothstep(.83,1.27,wisp) * smoothstep(.025,.205,ray.y);
        float3 vapor = lerp(sky + light * .56, .57 * mist + .33 * light, saturate((wisp-.87)*2.5));
        sky = lerp(sky, vapor + light * pow(sun,9) * .54, cloud);
    }
    sky += light * (.54*pow(sun,8) + 2.4*pow(sun,110) + 9*smoothstep(.9996,.99975,sun));
    // Distant ridges run continuously around the horizon. Fade gently
    // into the same air as the farthest geometry at the treeline.
    if (ray.y < .38)
    {
        float2 bearing = normalize(ray.xz + 1e-6);
        float peak = Ridge(bearing,0);
        float face = saturate(.37 + 8*(Ridge(bearing + float2(-bearing.y,bearing.x)*.04,0) - peak));
        float2 basin = bearing * 56 + ray.y * float2(9,-15);
        float rock = Grain(basin + .54*Grain(basin*3.1)) + .37*Grain(basin*5 + ray.y*26);
        float cap = smoothstep(.192,.236,ray.y + .057 * rock - (peak - ray.y) * .56);
        float3 limestone = lerp(mist * (.64 + .37*rock), light * (.74 + face), cap * .62) + face * light * .087;
        sky = lerp(sky, limestone, 1-smoothstep(peak-.002, peak+.002, ray.y));
        peak = Ridge(bearing,1) + Grain(bearing * 412)*.012;
        float3 pine = mist * float3(.53,.71,.79) + .04 * rock;
        sky = lerp(sky,pine,1-smoothstep(peak-.003,peak+.002,ray.y));
        float nearRidge = .043 * Grain(bearing * 6.35) + .038 * Grain(bearing*14)
                        + .012 * Grain(bearing*127) + .017 * Grain(bearing*354);
        sky = lerp(sky, mist * float3(.44,.62,.61), 1 - smoothstep(nearRidge-.008,nearRidge,ray.y));
        sky = lerp(mist, sky, smoothstep(-.122,.12,ray.y));
    }
    return float4(sky, 1);
}
