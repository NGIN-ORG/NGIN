#define NGIN_SURFACE
#include "../../NGIN.Renderer/shaders/Texture.hlsli"
#include "ThreeD.hlsli"

Texture2D<float4> normalMap : register(t5);
Texture2D<float4> ormMap : register(t6);

// Derive the frame from world-space gradients. Keep mirrored UVs and fall
// back to the geometric normal on palette swatches with constant coordinates.
float3 SurfaceNormal(Varyings input, float3 n, float3 dx, float3 dy)
{
    float2 du = ddx(input.uv);
    float2 dv = ddy(input.uv);
    float3 t = dx * dv.y - dy * du.y;
    float3 b = dy * du.x - dx * dv.x;
    float determinant = du.x * dv.y - du.y * dv.x;
    float3 sampled = normalMap.Sample(pointSampler, input.uv).xyz * 2 - 1;
    if (!input.maps.y || abs(determinant) < 1e-14 || dot(t, t) < 1e-20 || dot(b, b) < 1e-20)
        return n;
    t = normalize(t) * sign(determinant);
    float3 bitangent = cross(n, t);
    bitangent *= sign(dot(bitangent, b) * determinant);
    return normalize((t * sampled.x + bitangent * sampled.y) * input.factors.y + n * max(.001, sampled.z));
}

float4 main(Varyings input) : SV_Target0
{
    float3 dx = ddx(input.relative);
    float3 dy = ddy(input.relative);
    float3 n = SurfaceNormal(input, normalize(cross(dy, dx)), dx, dy);
    float4 color = albedo.Sample(pointSampler, input.uv) * input.material * input.baseColor;
    float3 orm = input.maps.z ? ormMap.Sample(pointSampler, input.uv).rgb : 1;
    clip(color.a - max(input.factors.w, CoverageThreshold(input.position.xy)));

    float3 emission = input.emissionRoughness.rgb;
    if (input.maps.x == 2) return float4(color.rgb + emission, 1); // unlit
    float3 sky = lerp(float3(.31, .27, .23), float3(.65, .77, .94), n.y * .5 + .5);
    float3 l = normalize(float3(-.65, .8, .55));
    float3 key = float3(.84, .75, .59);
    float nl = saturate(dot(n, l));
    if (input.maps.x == 0) return float4(color.rgb * (sky + nl * key), 1); // palette

    // Metallic-roughness GGX with height-correlated Smith visibility.
    float3 v = normalize(-input.relative);
    float3 h = normalize(l + v);
    float nv = max(.001, dot(n, v));
    float nh = saturate(dot(n, h));
    float vh = saturate(dot(v, h));
    float rough = max(.08, input.emissionRoughness.a * orm.g);
    float metal = input.factors.x * orm.b;
    float ao = lerp(1, orm.r, input.factors.z);
    float a2 = rough * rough * rough * rough;
    float d = nh * nh * (a2 - 1) + 1;
    float distribution = a2 / (d * d); // key radiance includes pi
    float visibility = .5 / (nl * sqrt(nv * nv * (1 - a2) + a2) + nv * sqrt(nl * nl * (1 - a2) + a2));
    float3 f0 = lerp(.04, color.rgb, metal);
    float3 fresnel = lerp(f0, 1, pow(1 - vh, 5));
    float3 diffuse = color.rgb * (1 - metal);
    float3 direct = (diffuse * (1 - fresnel) + fresnel * distribution * visibility) * key * nl;
    if (input.maps.x == 3) direct += key * diffuse * saturate(dot(-n, l)) * .45; // foliage
    float3 ambient = sky * ao * (diffuse * (1 - f0) + f0 * (1 - .5 * rough));
    return float4(emission + direct + ambient, 1);
}
