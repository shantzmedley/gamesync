// Meshes and lines. Positions arrive in world space with lighting already
// baked into the vertex color.
cbuffer Camera : register(b0, space1)
{
    float4x4 viewProjection;
};

struct Input
{
    float3 position : TEXCOORD0;
    float4 color : TEXCOORD1;
};

struct Output
{
    float4 color : TEXCOORD0;
    float4 position : SV_Position;
};

Output main(Input input)
{
    Output output;
    output.color = input.color;
    output.position = mul(viewProjection, float4(input.position, 1.0f));
    return output;
}
