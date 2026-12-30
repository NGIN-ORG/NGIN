#define MEADOW_CLOUDS 1
#include "Daylight.hlsli"

// Estimate extinction from the current view sample up toward the sun.
// Distances grow along the light path so nearby lobes cast sharper shadows.
float OpticalDepth(float3 p, bool fine)
{
    float rise = CloudFloor + CloudDepth - p.y;
    float extent = min(475, rise / max(0.01, Sun.y));
    float3 q = Sun * extent;
    float density = 0;
    if (fine)
    {
        density += 0.07 * CloudDensity(p + q * 0.035, 0);
        density += 0.13 * CloudDensity(p + q * 0.135, 0);
        density += 0.21 * CloudDensity(p + q * 0.305, 0);
        density += 0.27 * CloudDensity(p + q * 0.545, 0);
        density += 0.32 * CloudDensity(p + q * 0.840, 0);
    }
    else
    {
        density += 0.14 * CloudDensity(p + q * 0.070, 0);
        density += 0.32 * CloudDensity(p + q * 0.300, 0);
        density += 0.54 * CloudDensity(p + q * 0.730, 0);
    }
    return extent * 0.031 * density;
}

float3 Stratocumulus(float3 eye, float3 ray, float2 pixel, float3 sky)
{
    float start = (CloudFloor - eye.y) / ray.y;
    float end = min(15000, start + CloudDepth / ray.y);
    float visibility = 1 - smoothstep(4500, 13000, start);
    if (visibility <= 0) return sky;
    float3 sun = SunlightColor();
    float3 diffuse = AmbientSky();
    float forward = saturate(dot(ray, Sun));
    float halo = rcp(1 + 8.6 * (1 - forward));
    if (skyView.weather.w < 0.5)
    {
        float3 p = eye + ray * (start + (0.21 * CloudDepth) / ray.y);
        float coverage = ThinCloud(p);
        float sunward = ThinCloud(p + Sun * 70);
        float3 light = 0.65 * diffuse + sun * (0.7 - 0.55 * sunward + 0.5 * halo);
        return lerp(sky, light, coverage * visibility);
    }

    bool fine = skyView.weather.w > 1.5;
    int count = fine ? 60 : 36;
    float stride = (end - start) / count;
    // A fixed subinterval offset avoids horizontal bands and stays identical
    // on repeated captures. There is deliberately no cross-frame state.
    float noise = frac(52.982 * frac(dot(pixel, float2(0.06711, 0.00584))));
    float first = start + stride * (0.44 + 0.12 * noise);
    float transmittance = 1;
    float3 light = 0;
    [loop] for (int i = 0; i < count; ++i)
    {
        float3 p = eye + ray * (first + stride * i);
        float d = CloudDensity(p, stride);
        if (d < 0.001) continue;
        float h = (p.y - CloudFloor) / CloudDepth;
        float tau = OpticalDepth(p, fine);
        // Shield light inside each occupied step as well as in the
        // secondary march. This preserves shading in the first few metres.
        float illumination = 0.36 + 0.64 * smoothstep(0.04, 0.47, h);
        float direct = (0.42 + 0.97 * halo * halo) * exp(-1.28 * tau - 0.95 * d) * illumination;
        // A wider, less occluded lobe approximates light returning from
        // neighbouring droplets. Downward faces mostly see bounced skylight.
        float bounce = (0.123 + 0.14 * halo) * exp(-0.34 * tau) * illumination;
        float3 source = diffuse * (0.24 + 0.69 * h);
        source += sun * (direct + bounce) * lerp(1, 0.58, Overcast());
        float opacity = 1 - exp(-d * stride * 0.031);
        light += transmittance * opacity * source;
        transmittance *= 1 - opacity;
        if (transmittance < 0.009) break;
    }
    // Scatter distant banks toward the same haze used for the ridge.
    float veil = 1 - exp(-start * 0.000080);
    light = lerp(light, AirLight(ray) * (1 - transmittance), veil);
    return lerp(sky, light + transmittance * sky, visibility);
}

float4 main(float4 position : SV_Position, float3 direction : TEXCOORD0,
            nointerpolation float seconds : TEXCOORD1, nointerpolation Climate climate) : SV_Target0
{
    skyView = FromClimate(climate);
    skyView.eyeTime.w = seconds;
    float3 ray = normalize(direction);
    float3 sky = SkyLight(ray);
    if (ray.y > 0.03 && skyView.weather.x > 0)
    {
        // Thin high streaks remain behind the lower cumulus.
        float2 at = ray.xz / (0.10 + ray.y) - float2(0.0011, 0.0008) * WindClock();
        float shear = CloudVolume(float3(at.x * 2.7, 5, at.y * 1.9));
        float3 p = float3(3.2 * at.x - 0.9 * at.y, 13, 10.1 * at.y + 3.2 * at.x + 0.98 * shear);
        float veil = CloudVolume(p) * 0.45 + CloudVolume(p * 2.7) * 0.31 + CloudVolume(p * 5.7) * 0.24;
        float wisps = 0.068 * smoothstep(0.40, 0.84, veil) * smoothstep(0.03,0.27,ray.y);
        sky = lerp(sky, AmbientSky() + SunlightColor() * 0.23, wisps * saturate(3 * skyView.weather.x));
        sky = Stratocumulus(skyView.eyeTime.xyz, ray, position.xy, sky);
    }
    return float4(sky, 1);
}
