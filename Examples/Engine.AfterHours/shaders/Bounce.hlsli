float3 Bounce(float3 p,float3 n,float door,bool lab)
{
    float3 origin=FieldOrigin(lab), spacing=FieldStep(lab);
    if(any(p<origin-.4) || any(p>origin+Last*spacing+.4)) return 0;
    float3 g=clamp((p+.17*spacing*n-origin)/spacing,0,Last-.001);
    int3 base=int3(g);
    float3 f=g-base;
    int3 face=int3(0,2,4)+int3(n.x<0,n.y<0,n.z<0);
    float3 total=0;
    float sum=0;
    [unroll] for(int i=0;i<8;i++)
    {
        int3 offset=int3(i&1,(i>>1)&1,i>>2);
        int3 k=base+offset;
        float3 delta=origin+spacing*k-p;
        float3 t=lerp(1-f,f,offset);
        float w=t.x*t.y*t.z*saturate(.6+dot(delta,n)*2);
        if(!ClearPath(p,p+delta,door)) w=0;
        int2 uv=int2(k.x+k.z*18,k.y*12);
        float3 axis=abs(delta);
        int j=axis.x>axis.y && axis.x>axis.z?0:axis.y>axis.z?1:2;
        int2 vis=uv+int2(0,4*j+2*(delta[j]>0));
        float mean=field.Load(int3(vis,0)).a;
        float2 info=field.Load(int3(vis+int2(0,1),0)).rg;
        float variance=max(.001,info.x-mean*mean);
        w*=info.y;
        float d=max(0,length(delta)-mean);
        w*=variance/(variance+d*d);
        float3 radiance=0;
        [unroll] for(int l=0;l<3;l++)
            radiance+=field.Load(int3(uv+int2(0,face[l]*2),0)).rgb*n[l]*n[l];
        total+=radiance*w;
        sum+=w;
    }
    return total/max(.03,sum);
}
