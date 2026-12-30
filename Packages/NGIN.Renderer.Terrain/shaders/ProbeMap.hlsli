// Both fields share the twelve-row format from ProbeIntegrate.hlsli.
// A building uses its own fitted volume. A streamed world adds a second
// volume on a stationary metre grid, translated in whole cells only.
struct ProbeMap
{
    float3 origin, spacing;
    int3 count;
    int column;
};
ProbeMap SelectProbes(float4 roomOrigin,float4 roomStep,float4 outerOrigin,float4 counts,bool outdoor)
{
    ProbeMap m;
    m.origin=outdoor?outerOrigin.xyz:roomOrigin.xyz;
    m.spacing=outdoor?outerOrigin.www:roomStep.xyz;
    m.count=int3(outdoor?counts.wyw:counts.xyz);
    m.column=outdoor?int(counts.x*counts.z):0;
    return m;
}
