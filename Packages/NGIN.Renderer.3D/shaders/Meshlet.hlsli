struct View
{
    row_major float4x4 projection;
    row_major float4x4 cullingProjection;
    float2 extent;
    float errorPixels;
    float hysteresis;
    uint instances;
    uint patches;
    uint levels;
    uint flags;
    uint capacity;
    uint pad0, pad1, pad2;
};
struct Object
{
    float4 x, y, z;
    float4 material;
    uint2 id;
    uint2 padding;
};
struct Level
{
    uint firstIndex;
    uint indexCount;
    uint detail;
    float error;
};
