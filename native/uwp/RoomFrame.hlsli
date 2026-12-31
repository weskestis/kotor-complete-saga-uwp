cbuffer Frame : register(b0)
{
    row_major float4x4 viewProjection;
    float4 eye;
    float4 forward;
    float4 right;  // XYZ scaled to frustum, W inverse pixel width
    float4 up;     // XYZ scaled to frustum, W inverse pixel height
};

cbuffer Material : register(b1)
{
    float4 translation; // offset.xyz, sin(yaw)
    float4 rotation;    // cos(yaw), texture slice, movable, palette offset + 1
    float4 tint;        // RGB and mode. Negative W selects geometry inspection.
    float4 features;    // base texture, baked light, cube reflection, clamp UV
    float4 tilt;        // cos(pitch), sin(pitch), cos(roll), sin(roll)
    float4 surfaceMode; // opacity, particle geometry, reserved
    float4 lights[4];   // Two pairs of position/radius and color/strength
};
