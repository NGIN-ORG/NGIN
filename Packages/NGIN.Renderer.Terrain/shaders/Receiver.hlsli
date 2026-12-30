// The forward pass still owns the BRDF and the atmosphere. Export only
// the diffuse response to unit incident light, and the oriented normal.
#ifdef GI_STONE
#include "SurfaceNormals.hlsli"
static float3 receiverPlane;
#endif
static float4 receiverNormal;
static float4 receiverColor;

struct ReceiverResult
{
    float4 color : SV_Target0;
    float4 motion : SV_Target1;
    float4 normal : SV_Target2;
    float4 diffuse : SV_Target3;
};

float Receiver(float3 n, float3 albedo, float distance, bool leaf)
{
#ifdef GI_STONE
    // Architectural meshes have no raster jitter. Their ray scene covers
    // the whole building, including both ends of the Sponza galleries.
    float weight=1-smoothstep(44,55,distance);
    receiverNormal=StoneNormals(receiverPlane,n);
#else
    float weight=1-smoothstep(24,40,distance);
    receiverNormal=float4(.5+.5*n,leaf ? .5 : 1);
#endif
    receiverColor=float4(albedo,weight);
    return weight;
}

ReceiverResult ExportReceiver(float4 color,float4 motion)
{
    ReceiverResult o={color,motion,receiverNormal,receiverColor};
    return o;
}
