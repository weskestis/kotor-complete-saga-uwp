// SPDX-License-Identifier: GPL-3.0-or-later
cbuffer Rotation : register(b0) { float2 yaw; };

struct PreviewVertex {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float light : TEXCOORD1;
};

// Each face spans a complete image with V increasing down the surface.
static const float2 corners[6] = {
    float2(0,0), float2(1,0), float2(1,1),
    float2(0,0), float2(1,1), float2(0,1)
};
static const float3 normals[6] = {
    float3(0,0,-1), float3(1,0,0), float3(0,0,1),
    float3(-1,0,0), float3(0,1,0), float3(0,-1,0)
};
static const float3 rights[6] = {
    float3(1,0,0), float3(0,0,1), float3(-1,0,0),
    float3(0,0,-1), float3(1,0,0), float3(1,0,0)
};

float3 turn(float3 p) {
    float x = yaw.x*p.x + yaw.y*p.z;
    float z = yaw.x*p.z - yaw.y*p.x;
    // Tilt the view down by 25 degrees.
    return float3(x, 0.906308*p.y + 0.422618*z, 0.906308*z - 0.422618*p.y);
}

PreviewVertex main(uint id : SV_VertexID) {
    uint face = id / 6;
    float2 uv = corners[id % 6];
    float3 n = normals[face];
    float3 u = rights[face];
    float3 v = cross(n, u);
    float3 p = turn(n + u*(uv.x*2-1) + v*(uv.y*2-1));
    float w = p.z + 4.85;

    PreviewVertex result;
    // Perspective projection in the 1000 x 685 logical preview viewport.
    result.position = float4(2.85*0.685*p.x, 2.85*p.y + 0.13*w, w-0.5, w);
    result.uv = uv;
    result.light = 0.46 + 0.54*saturate(dot(turn(n), normalize(float3(-0.48,0.66,-0.58))));
    return result;
}
