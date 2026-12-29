// World-space foliage extinction. Each column holds lower / upper
// elevations, total vertical optical depth and extinction per metre.
// The field travels with its ray scene, including during async replacement.
StructuredBuffer<float4> crownColumns : register(t11);

float CrownDepth(float3 p,float3 d,float distance)
{
    float3 grid=settings[0].canopy.xyz;
    if(grid.z==0) return 0;
    float tau=0;
    // Integrate four short segments. Clip each to the column's vertical
    // span, including the first segment when starting inside a crown.
    float stride=min(distance*.25,4);
    float span=max(.25,abs(d.y)*stride);
    [unroll] for(uint i=0;i<4;i++)
    {
        float3 q=p+d*((i+.5)*stride);
        int2 cell=int2(floor(q.xz-grid.xy));
        if(all(cell>=0) && all(cell<int(grid.z)))
        {
            float4 c=crownColumns[cell.y*int(grid.z)+cell.x];
            float height=min(c.y,q.y+.5*span)-max(c.x,q.y-.5*span);
            tau+=c.w*saturate(height/span);
        }
    }
    return tau*stride;
}
