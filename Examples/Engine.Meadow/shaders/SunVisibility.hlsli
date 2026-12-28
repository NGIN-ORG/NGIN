float CloudLight(float3 world)
{
    float2 ground = world.xz - world.y * Sun.xz / max(Sun.y,0.05);
    if(skyView.shadow.w>31) ground -= skyView.shadow.xz;
    float2 offset = ground / 640;
    float direct = cloudMap.SampleLevel(clampLinear,0.5+offset,0).r;
    return lerp(direct,1 - 0.65 * skyView.weather.x,smoothstep(0.39,0.5,max(abs(offset.x),abs(offset.y))));
}

float RidgeLight(float3 world, float3 normal, float side)
{
    if (skyView.params.x < 0.5) return 1;
    float4 area=skyView.shadow.w>31 ? float4(skyView.shadow.xyz,300) : float4(0,0,0,180);
    float3 light=SunProjection(world+normal*area.w/side,Sun,area,side);
    float edge=max(abs(light.x),abs(light.y));
    if(edge>=1 || light.z<0 || light.z>1) return 1;
    float2 t=(light.xy*float2(.5,-.5)+.5)*side-.5;
    float2 f=frac(t);
    int2 at=clamp(int2(floor(t)),0,int(side)-2);
    float z=light.z-.45/side;
    float a=step(z,ridgeMap.Load(int3(at,0)));
    float b=step(z,ridgeMap.Load(int3(at+int2(1,0),0)));
    float c=step(z,ridgeMap.Load(int3(at+int2(0,1),0)));
    float d=step(z,ridgeMap.Load(int3(at+1,0)));
    return lerp(lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y),1,smoothstep(.86,1,edge));
}

float Visibility(float3 world, float3 normal)
{
    uint width, height;
    shadowMap.GetDimensions(width,height);
    float texel = 2*skyView.shadow.w / width;
    float slope = 1 - abs(dot(normal,Sun));
    float3 samplePoint = world + normal * texel * (0.32 + 1.05 * slope);
    float3 light = SunProjection(samplePoint,Sun,skyView.shadow,width);
    float edge = max(abs(light.x), abs(light.y));
    float farLight = edge>.82 || light.z<0 || light.z>1 ? RidgeLight(world,normal,width) : 1;
    if (edge >= 1 || light.z < 0 || light.z > 1) return farLight;
    float2 uv = (light.xy * float2(0.5,-0.5) + 0.5) * width - 0.5;
    float2 f = frac(uv);
    int2 base = int2(floor(uv));
    float z = light.z - (0.65 + slope) * texel / (5*skyView.shadow.w);
    float visibility = 0;
    // 3x3 tent filter, centered between texels. Linear weights across the
    // kernel prevent the sharp nine-step bands of a nearest-depth box filter.
    [unroll] for (int y = -1; y <= 2; ++y)
    {
        [unroll] for (int x = -1; x <= 2; ++x)
        {
            float2 weight = 2 - abs(float2(x,y) - f);
            int2 at = clamp(base + int2(x,y), 0, int(width)-1);
            visibility += weight.x * weight.y * step(z, shadowMap.Load(int3(at,0)));
        }
    }
    return lerp(visibility / 16, farLight, smoothstep(0.82, 1, edge));
}
