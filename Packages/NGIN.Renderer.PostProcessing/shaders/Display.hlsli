struct DisplayPacket
{
    float4 config, balance, grade;
};

struct DisplayVaryings
{
    nointerpolation float4 config : TEXCOORD18;
    nointerpolation float4 balance : TEXCOORD19;
    nointerpolation float4 grade : TEXCOORD20;
};

#ifdef POST_VERTEX
StructuredBuffer<DisplayPacket> settings : register(t5);
DisplayVaryings ReadDisplay()
{
    DisplayVaryings result;
    result.config = settings[0].config;
    result.balance = settings[0].balance;
    result.grade = settings[0].grade;
    return result;
}
#endif
