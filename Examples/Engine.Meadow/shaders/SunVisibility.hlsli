Texture2D<float> detailMap : register(t13);

float CloudLight(float3 world)
{
    float2 ground = world.xz - world.y * Sun.xz / max(Sun.y,0.05);
    if(skyView.cascades.x>0) ground -= skyView.shadow.xz;
    float2 offset = ground / 640;
    float direct = cloudMap.SampleLevel(clampLinear,0.5+offset,0).r;
    return lerp(direct,1 - 0.65 * skyView.weather.x,smoothstep(0.39,0.5,max(abs(offset.x),abs(offset.y))));
}

float RidgeLight(float3 world, float3 normal, float side)
{
    if (skyView.params.x < 0.5) return 1;
    float4 area=float4(skyView.shadow.xyz*skyView.cascades.x,skyView.cascades.z);
    float3 light=SunProjection(world+normal*area.w/side,Sun,area,side,5*area.w);
    float edge=max(abs(light.x),abs(light.y));
    if(edge>=1 || light.z<0 || light.z>1) return 1;
    float2 t=(light.xy*float2(.5,-.5)+.5)*side-.5;
    float2 f=frac(t);
    int2 at=clamp(int2(floor(t)),0,int(side)-2);
    float z=light.z-.45/side;
    float4 taps=step(z,ridgeMap.GatherRed(clampLinear,(at+1)/side));
    float a=taps.w, b=taps.z, c=taps.x, d=taps.y;
    return lerp(lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y),1,smoothstep(.86,1,edge));
}

float ClassicVisibility(float3 world, float3 normal)
{
    uint width, height;
    shadowMap.GetDimensions(width,height);
    float texel = 2*skyView.shadow.w / width;
    float slope = 1 - abs(dot(normal,Sun));
    float3 samplePoint = world + normal * texel * (0.32 + 1.05 * slope);
    float3 light = SunProjection(samplePoint,Sun,skyView.shadow,width,skyView.cascades.y);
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

// Each tap compares against the plane through the receiver. The light Y
// axis points up, while texture rows run down. Clamp grazing slopes so a
// near-parallel triangle cannot pull a shadow across an unrelated face.
float ReceiverVisibility(Texture2D<float> map, float3 light, float3 normal, float radius,
                         float side, bool soft)
{
    float texel = 2*radius/side;
    float depth = skyView.cascades.y;
    float3 right = normalize(cross(float3(0,1,0),Sun));
    float3 up = cross(Sun,right);
    float facing = dot(normal,Sun);
    float2 slope = float2(dot(normal,right),-dot(normal,up)) *
                   ((facing<0 ? -1 : 1) / max(.22,abs(facing)));
    float2 uv = (light.xy*float2(.5,-.5)+.5)*side-.5;
    int2 base = int2(floor(uv));
    float2 f = frac(uv);
    float bias = max(.00035,texel*(.14+.7*(1-smoothstep(.04,.32,abs(facing)))));
    float z = light.z - bias/depth;
    // A small fixed search estimates blocker separation in metres.
    // Change weights continuously over contiguous texels. Moving a small
    // set of taps apart instead produced a comb along high contrast edges.
    [branch] if (soft)
    {
        float sum=0, count=0;
        [unroll] for (int j=-2;j<=2;++j)
        [unroll] for (int i=-2;i<=2;++i)
        {
            int2 at=clamp(int2(round(uv))+2*int2(i,j),0,int(side)-1);
            float gap=(z-map.Load(int3(at,0)))*depth + dot(slope,at-uv)*texel;
            if(gap>texel) { sum+=gap; count+=1; }
        }
        float spread=clamp(.00465*sum/(max(1,count)*texel),0,2);
        [branch] if(spread>0)
        {
            float radiusInTexels=2+spread;
            float total=0, lit=0;
            [loop] for(int row=-3;row<=4;++row)
            [loop] for(int col=-3;col<=4;++col)
            {
                float2 delta=float2(col,row)-f;
                float2 w=max(0,radiusInTexels-abs(delta));
                int2 at=clamp(base+int2(col,row),0,int(side)-1);
                float receiver=z+dot(slope,delta)*texel/depth;
                lit+=w.x*w.y*step(receiver,map.Load(int3(at,0)));
                total+=w.x*w.y;
            }
            return lit/total;
        }
    }
    // Four 2x2 gathers cover the continuous tent. Gather order starts
    // at bottom left and runs counter-clockwise in texture coordinates.
    float visibility=0;
    [unroll] for(int y=-1;y<=1;y+=2)
    [unroll] for(int x=-1;x<=1;x+=2)
    {
        float2 delta=float2(x,y)-f;
        float4 dx=delta.x+float4(0,1,1,0);
        float4 dy=delta.y+float4(1,1,0,0);
        float4 weight=(2-abs(dx))*(2-abs(dy));
        float4 receiver=z+(slope.x*dx+slope.y*dy)*texel/depth;
        float4 depths=map.GatherRed(clampLinear,(base+int2(x,y)+1)/side);
        visibility+=dot(weight,step(receiver,depths));
    }
    return visibility/16;
}

float Coverage(float3 light)
{
    float edge=max(abs(light.x),abs(light.y));
    return (1-smoothstep(.8,1,edge))*smoothstep(0,.04,min(light.z,1-light.z));
}

float Visibility(float3 world, float3 normal, bool opaque = false)
{
    uint width,height;
    shadowMap.GetDimensions(width,height);
    bool levels=skyView.effects.y==6;
    if (skyView.effects.x==1 && !levels) return ClassicVisibility(world,normal);
    float4 layout=skyView.cascades;
    float detail=0, close=0;
    bool soft=skyView.effects.x==4 && opaque;
    [branch] if(layout.w>0)
    {
        uint side;
        detailMap.GetDimensions(side,height);
        float3 p=SunProjection(world,Sun,float4(skyView.shadow.xyz,layout.w),side,layout.y);
        detail=Coverage(p);
        [branch] if(detail>0)
            close=levels?1:ReceiverVisibility(detailMap,p,normal,layout.w,side,soft);
        if(detail>=1) return close;
    }
    float3 light=SunProjection(world,Sun,skyView.shadow,width,layout.y);
    float weight=Coverage(light);
    float primary=0, wide=0;
    [branch] if(weight>0)
        primary=levels?.56:ReceiverVisibility(shadowMap,light,normal,skyView.shadow.w,width,soft && layout.w==0);
    [branch] if(weight<1)
        wide=levels?.16:RidgeLight(world,normal,width);
    return lerp(lerp(wide,primary,weight),close,detail);
}
