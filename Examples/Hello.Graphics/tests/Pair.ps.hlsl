struct Outputs
{
    float4 color : SV_Target0;
    float4 light : SV_Target1;
};

Outputs main()
{
    Outputs result;
    result.color = float4(1, 0, 0, .5);
    result.light = float4(.25, .125, 0, .5);
    return result;
}
