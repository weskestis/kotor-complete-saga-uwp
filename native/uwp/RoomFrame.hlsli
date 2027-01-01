cbuffer Frame : register(b0)
{
    row_major float4x4 viewProjection;
    float4 eye;
    float4 forward;
    float4 right;  // XYZ scaled to frustum, W inverse pixel width
    float4 up;     // XYZ scaled to frustum, W inverse pixel height
    float4 fogData;    // RGB, start distance
    float4 atmosphere; // Ambient tint, reciprocal fog interval
    float4 filterTint; // RGB, saturation (negative disables)
    float4 display;    // Scan noise, time, horizontal lens shift, inset clearance
    float4 shadowArea; // Projected center, elevation and inverse half-width
    float4 shadowSource; // XY/Z light slope, opacity, depth pass
    float4 weaponLights[4]; // Two position/radius and color/strength pairs
};

cbuffer Material : register(b1)
{
    float4 translation; // offset.xyz, sin(yaw)
    float4 rotation;    // cos(yaw), texture slice, movable, palette offset + 1
    float4 tint;        // RGB and mode. Negative W selects geometry inspection.
    float4 features;    // base texture, baked light, cube reflection, clamp UV
    float4 tilt;        // cos(pitch), sin(pitch), cos(roll), sin(roll)
    float4 surfaceMode; // opacity, particle geometry, receives fog, fitted 4:3 backdrop
    float4 lights[4];   // Two pairs of position/radius and color/strength
    float4 bump;        // Water opacity, normal slice, normal scale, normal texture present
    float4 offsetUV;
    float4 emission;  // MDL self-illumination, cockpit flag
    float4 field;     // Skin effect color and texture frame, negative if absent
    float4 fieldUV;   // Scale and animated offsets
};

float3 shadowClip(float3 world)
{
    float2 plane = world.xy - world.z * shadowSource.xy;
    return float3((plane - shadowArea.xy) * shadowArea.w,
                  .5 - (world.z - shadowArea.z) * (1.0 / 32));
}
