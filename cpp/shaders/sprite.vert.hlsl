// Sprite sheet quads. Positions arrive in world space.
cbuffer Camera : register(b0, space1)
{
    float4x4 viewProjection;
};

struct Input
{
    float3 position : TEXCOORD0;
    float2 texCoord : TEXCOORD1;
    float4 color : TEXCOORD2;
};

struct Output
{
    float2 texCoord : TEXCOORD0;
    float4 color : TEXCOORD1;
    float4 position : SV_Position;
};

Output main(Input input)
{
    Output output;
    output.texCoord = input.texCoord;
    output.color = input.color;
    output.position = mul(viewProjection, float4(input.position, 1.0f));
    return output;
}
