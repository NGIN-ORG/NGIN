float4 main(float4 position : SV_Position, float3 direction : TEXCOORD0, nointerpolation float4 sunDay : TEXCOORD1) : SV_Target0
{
    float3 ray = normalize(direction);
    float sun = saturate(dot(ray,sunDay.xyz));
    float day = sunDay.w;
    float3 horizon = lerp(float3(.76,.38,.20),float3(.73,.92,1.02),day);
    float3 zenith = lerp(float3(.05,.085,.23),float3(.075,.35,.65),day);
    float3 sky = lerp(horizon, zenith, 1-exp(-max(ray.y,0)*3));
    sky += float3(1,.73,.38) * (.6*pow(sun,8) + 2.4*pow(sun,110) + 9*smoothstep(.9996,.99975,sun));
    return float4(sky, 1);
}
