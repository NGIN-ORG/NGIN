#include "SurfaceCache.hlsli"
#include "DDGI.hlsli"

RWStructuredBuffer<float4> atlas : register(u4);

// Invalidate all recycled slabs immediately, including those outside this
// frame's trace budget. A rapid turn back must not resurrect stale cells.
[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    uint level=GridLevel(id);
    Grid g=ProbeGrid(level);
    int3 cell=LogicalCell(g,id);
    uint base=CellAddress(g,cell);
    if(settings[0].cascade[3].y>0)
    {
        atlas[base]=float4(0,0,0,-1);
        atlas[base+1]=0;
    }
    else if(level && any(atlas[base+1].xyz!=g.origin+g.spacing*cell))
        atlas[base]=float4(0,0,0,-1);
}
