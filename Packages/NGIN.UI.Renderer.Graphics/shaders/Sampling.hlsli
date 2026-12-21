#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
Texture2D<float4> image : register(t1);

#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
SamplerState imageFilter : register(s2);
