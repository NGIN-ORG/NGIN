#ifdef __spirv__
[[vk::binding(3, 0)]]
#endif
cbuffer Grid : register(b0)
{
    uint count;
};
