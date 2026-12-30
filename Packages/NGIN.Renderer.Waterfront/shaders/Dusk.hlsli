float Hash(float2 p)
{
    float3 q=frac(p.xyx*float3(.1031,.103,.0973));
    q+=dot(q,q.yzx+33.33);
    return frac((q.x+q.y)*q.z);
}
float Noise(float2 p)
{
    float2 g=floor(p),f=frac(p);
    f=f*f*(3-2*f);
    return lerp(lerp(Hash(g),Hash(g+float2(1,0)),f.x),lerp(Hash(g+float2(0,1)),Hash(g+1),f.x),f.y);
}
float Cloud(float2 p)
{
    float density=0, scale=.52;
    [unroll] for(int i=0;i<5;i++)
    {
        density+=scale*Noise(p);
        p=mul(float2x2(1.91,-.77,.77,1.91),p)+3.7;
        scale*=.51;
    }
    return density;
}
float3 Horizon(float3 ray)
{
    float horizon=saturate(dot(ray,normalize(float3(-.44f,.13,1))));
    return lerp(float3(.287,.317,.484),float3(2.03,.582,.183),pow(horizon,7));
}
float3 Sky(float3 ray,float t)
{
    float y=max(.001,ray.y);
    float3 dusk=Horizon(ray);
    float3 sky=lerp(float3(.046,.108,.264),float3(.012,.036,.091),smoothstep(.15,.83,y));
    sky=lerp(dusk,sky,1-exp(-7*y));
    float glow=saturate(dot(ray,normalize(float3(-.44,.115,1))));
    sky+=float3(1,.32,.073)*(pow(glow,29)*.65+pow(glow,580)*2.9);
    float2 p=ray.xz*float2(.85,1.56)/(.06+y)+float2(.003*t,3);
    float density=Cloud(p);
    float edge=Cloud(p+float2(.053,-.067));
    float3 clouds=lerp(float3(.07,.101,.18),dusk*(.42+.47*pow(glow,7)),saturate(.49+5*(edge-density)-y*.49));
    return lerp(sky,clouds,smoothstep(.39,.724,density));
}
float3 Haze(float3 color,float3 ray,float distance)
{
    float fog=1-exp(-max(distance-7,0)*.0055);
    float3 ambient=lerp(float3(.055,.108,.208),Horizon(ray)*.825,saturate(.042+fog*.74));
    return lerp(color,ambient,fog);
}
