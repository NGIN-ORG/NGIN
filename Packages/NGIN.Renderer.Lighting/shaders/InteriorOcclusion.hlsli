// The including pass binds its reverse-Z Texture2D<float> as depthMap.
// Integrate (n dot direction) * sin(theta) between the eye direction
// and the visible horizon in one half-slice. The two components are the
// projection of the geometric normal onto the eye vector and slice axis.
float VisibleArc(float front,float side,float cosine)
{
    float sine=sqrt(saturate(1-cosine*cosine));
    return .5*(front*sine*sine+side*(acos(cosine)-cosine*sine));
}

// Restore short-range contact detail lost to patch and screen filtering.
// The cache already integrates broad visibility, so limit the correction
// to nearby geometry and only apply it to indirect diffuse irradiance.
float InteriorVisibility(int2 pixel,float2 size,float z,float3 ray,float3 n,float3 dx,float3 dy,float nearPlane)
{
    float3 eye=-normalize(ray);
    float front=saturate(dot(n,eye));
    if(front<=.01) return 1;
    float pixelSpan=z*length(dy);
    float visible=0,openArc=0;
    // Sample exactly along pixel rows, columns and diagonals. Fixed
    // directions and radii avoid animated grain and changing tap patterns.
    static const int2 axes[4]={int2(1,0),int2(1,1),int2(0,1),int2(-1,1)};
    [loop] for(int axis=0;axis<4;++axis)
    {
        int2 stepDir=axes[axis];
        float3 delta=stepDir.x*dx+stepDir.y*dy;
        float3 tangent=normalize(delta-eye*dot(delta,eye));
        float across=dot(n,tangent);
        float invLength=rsqrt(front*front+across*across);
        [unroll] for(int signIndex=0;signIndex<2;++signIndex)
        {
            int direction=signIndex==0 ? -1 : 1;
            float side=across*direction;
            float planeCos=clamp(-side*invLength,-1,1);
            float horizon=planeCos;
            [unroll] for(int tap=1;tap<=5;++tap)
            {
                int offset=int((1u<<tap)-1u)*direction;
                int2 q=pixel+stepDir*offset;
                float margin=min(min(q.x,q.y),min(size.x-1-q.x,size.y-1-q.y));
                float depth=nearPlane/max(depthMap.Load(int3(clamp(q,0,int2(size)-1),0)),1e-8);
                float3 d=(depth-z)*ray+depth*offset*delta;
                float dist2=max(dot(d,d),1e-9);
                float cosH=clamp(dot(d,eye)*rsqrt(dist2),-1,1);
                // Ignore coplanar samples and fade out silhouettes that
                // belong to a separate foreground object or leave the view.
                float confidence=smoothstep(.001,.003+.35*pixelSpan,dot(d,n));
                confidence*=saturate(margin*.25)*(1-smoothstep(.04*.04,.22*.22,dist2));
                horizon=max(horizon,lerp(planeCos,cosH,confidence));
            }
            visible+=VisibleArc(front,side,horizon);
            openArc+=VisibleArc(front,side,planeCos);
        }
    }
    float obscured=1-saturate(visible/max(openArc,.001));
    return 1-.42*obscured*smoothstep(.01,.18,front)*(1-smoothstep(8,14,z));
}
