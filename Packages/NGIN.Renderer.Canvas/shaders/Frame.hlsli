struct Screen
{
    float4 position : SV_Position;
    nointerpolation float4 camera : TEXCOORD0; // world origin and virtual extent
    nointerpolation float4 output : TEXCOORD1; // drawable size, seconds, flags (grid, no shadows, flat)
    nointerpolation float4 lights[4] : TEXCOORD2;
    nointerpolation float4 mapping : TEXCOORD6; // Target center and logical center
    nointerpolation float4 surface : TEXCOORD7; // Scale and plane extent
};
