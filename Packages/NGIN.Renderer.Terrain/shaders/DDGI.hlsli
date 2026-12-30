// Logical grid coordinates fit the room or describe a lattice window. Only
// the two scrolling levels wrap. Each cell has the same 25-float4 layout:
// 0 = relocation.xyz and validity (1 usable, 2 refine, 0 dormant, -1 recycled)
// 1 = nominal world position and last update frame
// 2..7 = irradiance/pi, with six-lobe distance moments packed into W
// 8..23 = 8x8 directional distance moments (two halves per direction).
// 24 = distances to local axis-aligned walls, packed positive/negative by axis
static const uint RoomCells=32*16*24;
static const uint NearCells=24*16*24;
static const uint Rows=25;

struct Grid
{
    float3 origin, spacing;
    int3 low, size;
    uint start;
};

Grid ProbeGrid(uint level)
{
    Grid g;
    float4 a=settings[0].cascade[level];
    g.spacing=level ? a.www : settings[0].roomStep.xyz;
    g.size=int3(level?24:32,16,24);
    g.low=level ? ((int3(a.xyz)%g.size)+g.size)%g.size : 0;
    // Sample lattice cell centres. Positions at exact half-metre boundaries
    // would otherwise coincide with floors and walls in modular architecture.
    g.origin=level ? (a.xyz+.5)*a.w : settings[0].roomOrigin.xyz;
    g.start=level ? RoomCells+(level-1)*NearCells : 0;
    return g;
}

uint GridLevel(uint logical)
{
    return logical<RoomCells ? 0 : (logical<RoomCells+NearCells ? 1 : 2);
}

int3 LogicalCell(Grid g,uint logical)
{
    int i=int(logical-g.start);
    return int3(i%g.size.x,i/(g.size.x*24),(i/g.size.x)%24);
}

uint CellAddress(Grid g,int3 k)
{
    int3 q=k+g.low;
    q-=int3(q>=g.size)*g.size;
    return Rows*(g.start+uint(q.x+g.size.x*(q.z+24*q.y)));
}

float2 UnpackDistance(float value)
{
    uint bits=asuint(value);
    return float2(f16tof32(bits&65535u),f16tof32(bits>>16));
}

float PackDistance(float2 moments)
{
    return asfloat(f32tof16(moments.x)|(f32tof16(moments.y)<<16));
}
