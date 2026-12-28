RWStructuredBuffer<uint> visits : register(u0);
RWStructuredBuffer<uint> grids : register(u1);

[numthreads(1, 1, 1)]
void main()
{
    // Two adjacent DispatchArguments records. The origin belongs to both grids.
    grids[0] = 1;
    grids[1] = 1;
    grids[2] = 1;
    grids[3] = 2;
    grids[4] = 3;
    grids[5] = 4;
    for (uint i = 0; i < 24; ++i)
        visits[i] = 0;
}
