#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"

layout(location = 0) out vec3 world;
layout(location = 1) flat out int isWater;

void main() {
    // Each instance is a separate two-row triangle strip, sharing its edge with the next row.
    ivec2 grid = ivec2(gl_VertexIndex / 2, gl_InstanceIndex + gl_VertexIndex % 2);
    vec2 xz = (vec2(grid) / TERRAIN_CELLS - 0.5) * TERRAIN_WIDTH;
    isWater = int(gl_InstanceIndex == TERRAIN_CELLS);
    float h = 0.0;
    if (isWater == 1) {
        xz = (vec2(gl_VertexIndex / 2, gl_VertexIndex % 2) - 0.5) * 4096.0;
    } else {
        h = textureLod(heightMap, heightUV(xz), 0.0).r;
    }
    world = vec3(xz.x, h, xz.y);
    gl_Position = scene.viewProjection * vec4(world, 1.0);
}
