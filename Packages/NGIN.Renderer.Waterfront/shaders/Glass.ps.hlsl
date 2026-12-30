#include "Frame.hlsli"
#include "Dusk.hlsli"
float4 main(Surface p): SV_Target0
{
    float3 toEye=normalize(p.eyeTime.xyz-p.world);
    float3 R=reflect(-toEye,float3(0,0,1));
    float2 uv=p.local.xy;
    float dirt=Noise(uv*float2(79,7))*.3+Noise(uv*16)*.36+Noise(uv*411)*.34;
    float2 g=uv*float2(94,71);
    float2 bead=frac(g)-.5;
    float size=Hash(floor(g));
    bead+=float2(.26*(Hash(floor(g)+7)-.5),.18*(size-.5));
    float wet=step(.73,size)*(1-smoothstep(.027,.051,dot(bead,bead)));
    wet*=1-smoothstep(.001,.006,length(ddy(uv)));
    R.xy+=wet*bead*.94;
    float a=.091+.7*pow(1-abs(toEye.z),4)+.121*dirt+.194*wet;
    float3 light=R.z>0?Sky(R,p.eyeTime.w)*float3(.45,.68,.77):float3(.33,.178,.083);
    float3 bulb=normalize(p.lampDoor.xyz-p.world);
    if(R.z<0) light+=p.pendantColor.rgb*.55*pow(saturate(dot(bulb,R)),450);
    light+=float3(.694,.728,.903)*wet*smoothstep(.04,.152,bead.y-bead.x);
    return float4(light*a,a);
}
