cbuffer Frame : register(b0)
{
    row_major float4x4 viewProjection;
    float4 eye;
    float4 forward;
    float4 right;  // XYZ scaled to frustum, W inverse pixel width
    float4 up;     // XYZ scaled to frustum, W inverse pixel height
};
