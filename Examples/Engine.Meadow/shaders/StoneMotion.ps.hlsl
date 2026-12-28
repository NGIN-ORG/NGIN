#define main StoneColor
#include "Meadow.ps.hlsl"
#undef main

// The terrain pass also binds its motion target. A stone fragment must
// reject the history of the ground behind it, as in StoneGI.
float4 main(Pixel p, out float4 motion : SV_Target1) : SV_Target0
{
    motion=0;
    return StoneColor(p);
}
