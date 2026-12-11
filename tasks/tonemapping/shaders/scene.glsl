#include "grid.h"

layout(set = 0, binding = 0) uniform sampler2D heightMap;
layout(push_constant) uniform Scene {
    mat4 viewProjection;
    vec4 eye;
    vec4 sun;       // Direction towards the sun, then intensity.
    vec4 material;  // Meters per tile, bump height in meters, ambient intensity.
    vec4 sunColor;  // Linear RGB.
} scene;

// UV endpoints coincide with the centers of the outermost height samples.
vec2 heightUV(vec2 xz) {
    vec2 grid = clamp(xz / TERRAIN_WIDTH + 0.5, 0.0, 1.0);
    return (grid * (TERRAIN_HEIGHT_SIZE - 1) + 0.5) / TERRAIN_HEIGHT_SIZE;
}
