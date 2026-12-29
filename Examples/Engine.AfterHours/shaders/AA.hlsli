// One-frame display filter. Detect coverage in a bounded brightness space,
// giving blue and red edges a little more weight than the exposure meter.
float EdgeLight(float3 rgb)
{
    return dot(rgb,float3(.26,.55,.19));
}

float Brightness(float3 rgb,float gain)
{
    float y=EdgeLight(rgb)*gain;
    return sqrt(y/(1+y));
}

float4 WeightedColor(float3 rgb,float gain)
{
    return float4(rgb,1)*rsqrt(1+EdgeLight(rgb)*gain);
}

// Follow the midpoint between two rows (or columns) on opposite sides
// of the edge. A bilinear tap gives the average of each pair. The sign
// says which side took over, the magnitude locates the step in pixels.
float FindStep(float2 midpoint,float2 along,float pairMean,float invContrast)
{
    const float stops[5]={1,2,3,5,8};
    float previous=0;
    [loop] for(int i=0;i<5;i++)
    {
        float2 at=midpoint+along*stops[i];
        float y=EdgeLight(hdr.SampleLevel(linearClamp,at,0).rgb);
        float shift=(y-pairMean)*invContrast;
        if(abs(shift)>.55) return sign(shift)*.5*(previous+stops[i]);
        previous=stops[i];
    }
    return -10;
}

float Coverage(float left,float right)
{
    // Fit a line between the two steps and integrate its overlap with
    // the centre pixel. A 45-degree diagonal cuts off one eighth of it.
    float a=abs(left),b=abs(right);
    if(left<0 && right<0) return 0;
    if(left>0 && right>0) return .28/min(2,a+b);
    float span=a+b;
    float cut=(left>0?b-a:a-b)*.5;
    if(cut>=.5) return cut/span;
    float tip=max(0,cut+.5);
    return .5*tip*tip/span;
}

float3 SpatialAA(float2 uv,float3 center,float exposure)
{
    uint width,height;
    hdr.GetDimensions(width,height);
    float2 dx=float2(1./width,0),dy=float2(0,1./height);
    float gain=2*exposure;
    float3 n=hdr.SampleLevel(linearClamp,uv-dy,0).rgb;
    float3 s=hdr.SampleLevel(linearClamp,uv+dy,0).rgb;
    float3 w=hdr.SampleLevel(linearClamp,uv-dx,0).rgb;
    float3 e=hdr.SampleLevel(linearClamp,uv+dx,0).rgb;
    float c=Brightness(center,gain);
    float4 crossY=float4(Brightness(n,gain),Brightness(s,gain),Brightness(w,gain),Brightness(e,gain));
    float hi=max(c,max(max(crossY.x,crossY.y),max(crossY.z,crossY.w)));
    float lo=min(c,min(min(crossY.x,crossY.y),min(crossY.z,crossY.w)));
    float threshold=.013+.048*hi;
    [branch] if(hi-lo<=threshold) return center;

    float3 nw=hdr.SampleLevel(linearClamp,uv-dx-dy,0).rgb;
    float3 ne=hdr.SampleLevel(linearClamp,uv+dx-dy,0).rgb;
    float3 sw=hdr.SampleLevel(linearClamp,uv-dx+dy,0).rgb;
    float3 se=hdr.SampleLevel(linearClamp,uv+dx+dy,0).rgb;
    float4 corners=float4(Brightness(nw,gain),Brightness(ne,gain),Brightness(sw,gain),Brightness(se,gain));
    float4 jump=abs(c-crossY);
    float2 variation=max(jump.xz,jump.yw)+.35*(abs(corners.xx-corners.zy)+abs(corners.ww-corners.yz));
    bool horizontal=variation.x>=variation.y;
    float2 sides=horizontal?jump.xy:jump.zw;
    float edge=max(sides.x,sides.y);
    float continuity=1-smoothstep(.25,.8,min(sides.x,sides.y)/max(.0001,edge));
    float coverage=0;
    float3 across=0;
    // An isolated hot pixel or thin stroke has no unambiguous other side.
    [branch] if(continuity>0 && edge>threshold)
    {
        bool positive=sides.y>sides.x;
        float2 normal=(positive?.5:-.5)*(horizontal?dy:dx);
        float2 tangent=horizontal?dx:dy;
        across=horizontal?(positive?s:n):(positive?e:w);
        float low=EdgeLight(center),high=EdgeLight(across);
        float pairMean=.5*(low+high),invContrast=2/(high-low);
        float a=FindStep(uv+normal,-tangent,pairMean,invContrast);
        float b=FindStep(uv+normal, tangent,pairMean,invContrast);
        coverage=Coverage(a,b)*continuity*smoothstep(threshold,2*threshold,edge);
    }

    // Limit energy spreading from isolated highlights. Keep smooth ramps,
    // continuous lines and low-contrast surface detail near their centre value.
    float avg=(dot(crossY,2.)+dot(corners,1.))/12;
    float subpixel=smoothstep(.27,.96,abs(c-avg)/(hi-lo));
    float4 mean=(2*(WeightedColor(n,gain)+WeightedColor(s,gain)+WeightedColor(w,gain)+WeightedColor(e,gain))
        +WeightedColor(nw,gain)+WeightedColor(ne,gain)+WeightedColor(sw,gain)+WeightedColor(se,gain))/12;
    float4 result=lerp(WeightedColor(center,gain),WeightedColor(across,gain),coverage);
    float strength=.58*subpixel*smoothstep(threshold,2*threshold,hi-lo)*(1-2*coverage);
    result=lerp(result,mean,strength);
    return result.rgb/result.a;
}
