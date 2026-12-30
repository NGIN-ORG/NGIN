// Integrate two wider lobes once on a lighting edit. Sampling the room
// through a rough conductor then costs two interpolated lookups per pixel.
Texture2D<float4> raw : register(t0);
RWTexture2D<float4> lobes : register(u1);
[numthreads(8,8,1)]
void main(uint2 at:SV_DispatchThreadID)
{
    uint size,height;
    raw.GetDimensions(size,height);
    int2 lo=int2(0,(at.y/size)*size);
    int2 hi=lo+int(size)-1;
    float3 medium=0, broad=0;
    float weight=0;
    for(int y=-3;y<=3;y++)
    for(int x=-3;x<=3;x++)
    {
        float w=exp2(-.32*(x*x+y*y));
        medium+=w*raw.Load(int3(clamp(int2(at)+int2(x,y),lo,hi),0)).rgb;
        broad+=w*raw.Load(int3(clamp(int2(at)+int2(x,y)*int(size/32),lo,hi),0)).rgb;
        weight+=w;
    }
    lobes[at]=raw.Load(int3(at,0));
    lobes[at+uint2(0,height)]=float4(medium/weight,1);
    lobes[at+uint2(0,height*2)]=float4(broad/weight,1);
}
