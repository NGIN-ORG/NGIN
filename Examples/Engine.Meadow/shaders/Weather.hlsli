// Linear luminance relative to the daylight exposure in Finish.ps.
// The same atmosphere illuminates foliage, water, sky and cloud particles.
// Positive cloud cover controls the extent of the layer, independent of fog.
float Overcast()
{
    return smoothstep(0.55, 0.96, skyView.weather.x);
}

float3 SunlightColor()
{
    // Slant optical depth relative to the midday sun. Approximate the
    // finite path near the horizon to avoid singularities at grazing angles.
    float mass = rcp(max(0, Sun.y) + 0.065);
    float3 loss = exp(-float3(0.052, 0.116, 0.255) * (mass - 1.31));
    return float3(1.9, 1.76, 1.55) * skyView.sun.w * loss * (1 - 0.34 * Overcast());
}

float3 AmbientSky()
{
    float daylight = smoothstep(0, 0.43, Sun.y);
    float3 zenith = lerp(float3(0.124, 0.129, 0.179), float3(0.41, 0.50, 0.68), daylight);
    return lerp(zenith, zenith * float3(1.05, 0.98, 0.81), Overcast()) * skyView.sun.w;
}

float3 AirLight(float3 ray)
{
    float sunset = 1 - smoothstep(0.02, 0.38, Sun.y);
    float mu = saturate(dot(ray, Sun));
    float3 haze = lerp(float3(0.43, 0.57, 0.77), float3(0.47, 0.204, 0.106), sunset);
    haze += float3(0.51, 0.25, 0.095) * (mu * mu * sunset);
    float3 diffuse = lerp(haze, haze * 0.54 + 0.12, Overcast());
    return diffuse * skyView.sun.w;
}

float3 SkyLight(float3 ray)
{
    float h = saturate(ray.y);
    float mu = dot(ray, Sun);
    float3 horizon = AirLight(ray);
    float3 zenith = float3(0.039, 0.114, 0.299) * (0.89 + 0.24 * mu * mu);
    zenith *= skyView.sun.w * lerp(0.35, 1, smoothstep(0, 0.46, Sun.y));
    zenith = lerp(zenith, 0.68 * horizon, Overcast());
    float3 air = lerp(zenith, horizon, exp(-6.60 * h));
    // Broad forward scattering and the much narrower solar aureole.
    float lobe = rcp(1 + 16 * max(0, 1 - mu));
    float aureole = rcp(1 + 420 * max(0, 1 - mu));
    float disc = smoothstep(0.999966, 0.999991, mu);
    return air + SunlightColor() * ((0.32 * lobe * lobe + 1.20 * aureole + 14 * disc)
                                      * (1 - 0.99 * Overcast()));
}

float3 ApplyAir(float3 color, float3 eye, float3 world)
{
    float3 delta = world - eye;
    // The mirror camera is below the river. Restrict its scattering to
    // the real path from the bank to the water plane. River() accounts
    // for the reflected path from there back up to the observer.
    if (skyView.params.y > 0 && eye.y < 0)
    {
        eye += delta * saturate(-eye.y / max(0.0001, delta.y));
        delta = world - eye;
    }
    float distance = max(length(delta), 0.001);
    float3 ray = delta / distance;
    float mu = saturate(dot(ray, Sun));
    // Solve the integral of exp(-height / scale) over the complete
    // eye-to-surface path. Use the horizontal limit at small height changes.
    float2 y = max(float2(eye.y, world.y), 0);
    float2 density = exp(-y / 5.2);
    float dy = y.y - y.x;
    float integral = abs(dy) < 0.05 ? density.x : 5.2 * (density.x - density.y) / dy;
    float mist = saturate(integral) * skyView.params.x * skyView.weather.y;
    // Keep blue aerial perspective even with local valley fog turned off.
    float3 air = float3(0.00053, 0.00067, 0.00081) * lerp(0.8, 1, skyView.params.x);
    air *= 1 + 0.32 * Overcast();
    float3 extinction = distance * (air + 0.0052 * mist);
    float3 scatter = AirLight(ray) * lerp(0.73, 0.57, saturate(mist));
    scatter += SunlightColor() * (0.20 * pow(mu, 9) * (1 - Overcast()));
    return lerp(scatter, color, exp(-extinction));
}

#ifdef MEADOW_CLOUDS
// Hardware bilinear interpolation along XZ. Green contains the red
// channel displaced by (+37,+17) texels, the next slice in the volume.
Texture2D<float4> cloudField : register(t1);
SamplerState cloudRepeat : register(s2);

static const float CloudFloor = 610;
static const float CloudDepth = 310;

float WindClock()
{
    return skyView.eyeTime.w * skyView.params.w;
}

float CloudVolume(float3 p)
{
    float3 cell = floor(p);
    float3 w = frac(p);
    w = w * w * (3 - 2 * w);
    float2 uv = cell.xz + cell.y * float2(37, 17) + w.xz + 0.5;
    float2 rg = cloudField.SampleLevel(cloudRepeat, uv / 256, 0).rg;
    return lerp(rg.x, rg.y, w.y);
}

float3 CloudSpace(float3 world)
{
    // At time zero the river lies between cloud banks. Translate the
    // whole field and tilt the upper lobes downwind.
    world.xz += float2(-3310, 1280) - WindClock() * float2(7.5, 2.8);
    world.xz += (world.y - CloudFloor) * float2(-0.19, 0.07);
    return world;
}

float CloudSupport(float3 p, float h)
{
    float region = CloudVolume(float3(p.x / 950 + 78, 0, p.z / 950 - 13));
    float3 q = p / float3(225, 192, 225) + float3(29, 0, -4);
    float bulk = CloudVolume(q);
    // Displace smaller billows around updrafts and vary condensation height
    // with humidity. Both the view and light rays use the same deformation.
    float3 eddy = float3(q.x * 1.82 + q.z * 1.2, q.y * 2.15, q.z * 1.82 - q.x * 1.2);
    float lobe = CloudVolume(eddy + (bulk - 0.5) * float3(0.82, -0.65, 0.46));
    float anvil = 0.17 * h * h + 0.35 * max(0, h - 0.48);
    float base = 0.36 * max(0, 1 + (0.50 - region) * 1.1 + (0.5 - lobe) * 0.62 - h * 10);
    return region * 0.38 + bulk * 0.44 + lobe * 0.18 - (anvil + base)
           + 0.64 * (skyView.weather.x - 0.48) - 0.557;
}

float CloudDensity(float3 world, float footprint)
{
    float h = (world.y - CloudFloor) / CloudDepth;
    if (h <= 0 || h >= 1) return 0;
    float3 p = CloudSpace(world);
    float support = CloudSupport(p,h);
    if (support < -0.10) return 0;
    float erosion = CloudVolume(p * 0.024);
    if (footprint > 0)
    {
        float gust = WindClock() * 0.036;
        float whorl = CloudVolume(p.yzx * 0.057 + gust + erosion * float3(0.79, 0.41, -0.92));
        float fine = CloudVolume(p.zxy * 0.128 + whorl * float3(1.11, -0.82, 0.64));
        // Distant steps can span many detail voxels. Fade erosion as that
        // happens to keep wispy edges from disintegrating into isolated dots.
        erosion = 0.50 + 0.60 * (erosion - 0.5) * (1 - smoothstep(28, 95, footprint))
                       + 0.26 * (whorl - 0.5) * (1 - smoothstep(16, 64, footprint))
                       + 0.14 * (fine - 0.5) * (1 - smoothstep(9, 40, footprint));
    }
    float d = smoothstep(-0.013, 0.158, support + (erosion - 0.5) * 0.180);
    return d * smoothstep(0, 0.045, h) * smoothstep(0, 0.12, 1 - h);
}

float ThinCloud(float3 world)
{
    float3 p = CloudSpace(world);
    float shape = CloudSupport(p, 0.21) + 0.018;
    return smoothstep(-0.055, 0.075, shape + 0.12 * (CloudVolume(p * 0.024) - 0.5));
}

float CloudShadow(float3 world)
{
    if (skyView.weather.x <= 0) return 1;
    float inv = rcp(max(0.001, Sun.y));
    float3 base = world + Sun * ((CloudFloor - world.y) * inv);
    if (skyView.weather.w < 0.5)
        return 1 - 0.88 * ThinCloud(base + Sun * (0.21 * CloudDepth * inv));
    // Skip fine erosion in the projected shadow. Its broad density field,
    // altitude and advection remain identical to those of the view ray.
    int steps = skyView.weather.w > 1.5 ? 16 : 9;
    float stride = (CloudDepth * inv) / steps;
    float tau = 0;
    [loop] for (int i = 0; i < steps; ++i)
    {
        float3 p = base + Sun * ((i + 0.5) * stride);
        tau += CloudDensity(p, 0) * stride * 0.031;
        if (tau > 5) break;
    }
    return exp(-tau);
}
#endif
