// Sample after the HDR resolve and before the display transform.
// In manual mode the input may alias the scene instead of a meter.
float PostExposure(Texture2D<float4> meter,bool automatic)
{
    return exp2(automatic ? meter.Load(int3(0,0,0)).x : 0);
}

float3 PostBloom(float3 scene,float3 blurred,float strength)
{
    return lerp(scene,blurred,strength);
}

// Display-referred overlay, left to right from -12 to +12 stops
// relative to middle grey. Discarded tails are dimmer. Cyan marks
// the current exposure and amber the (clamped) metering target.
float3 PostHistogram(Texture2D<float4> meter,float2 uv,float3 display)
{
    float2 p = (float2(uv.x,1-uv.y)-float2(.03,.055))/float2(.50,.21);
    if (any(p<0) || any(p>=1)) return display;
    float4 data = meter.Load(int3(min(127,int(p.x*128)),0,0));
    float3 color = display*.14+.035;
    float y = (p.y-.055)/.87;
    if (y>=0 && y<data.z) color = y<data.w ? float3(.83,.86,.89) : float3(.35,.38,.42);
    float stops = p.x*24-12;
    if (abs(stops)<.06 || (p.y<.03 && abs(stops-round(stops))<.09))
        color = max(color,.43);
    if (abs(stops+data.y)<.085 && p.y>.45) color = float3(1,.67,.18);
    if (abs(stops+data.x)<.085 && p.y<=.55) color = float3(.14,.9,1);
    return color;
}
